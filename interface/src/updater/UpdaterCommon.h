//
//  UpdaterCommon.h
//  interface/src/updater
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

// The parts of the software updater (1.1.5.3) that the Mac (UpdaterMac.mm) and Windows (UpdaterWin.cpp) halves share:
// plain C++ on QtCore only, no network, no files, so the unit tests in tests/updater-common run them directly.

#pragma once

#include <QtCore/QList>
#include <QtCore/QString>
#include <QtCore/QUrl>

namespace UpdaterCommon {

// The Updater's own settings, under private/ (world scripts can't write private/: SettingsScriptingInterface.cpp).
// The test feed is chosen only by the first, read once at start (security's MUST (f)).
inline constexpr const char* TEST_CHANNEL_KEY = "private/updater/testChannel";
inline constexpr const char* LAST_CHECKED_KEY = "private/updater/lastCheckedMs";
inline constexpr const char* PENDING_INSTALL_KEY = "private/updater/pendingInstallVersion";
// Windows: a staged update the quit refused to hand over ("Expired|<version>" or "Refused|<version>"), so the next start
// says once why (security's read 2, Q2); read, checked and removed at start
inline constexpr const char* NOT_INSTALLED_KEY = "private/updater/notInstalledAtQuit";

// security's MUST (e) and its n1: the update's notes link, kept only when it is an https link with no user, password or
// port, on darkride.ai, updates.darkride.ai or the engine's GitHub releases, and with no dot segments in its path,
// plain or %2e-encoded ("/releases/../../someone/else" can't reach another page). Anything else gives an empty QUrl,
// and Settings then shows no What's New.
QUrl filteredNotesUrl(const QUrl& url);

// A version as the app and the feeds write it: 1 to 4 numbers, digits only, each 0 to 99999, joined by dots ("1.1.5.3",
// "1.1.6"). Anything else (an empty part, a sign, a space, letters, a suffix like "-beta", a 5th number) is not a
// version: false, and numbers is left empty.
bool parseVersion(const QString& text, QList<int>* numbers);

// Compares two versions number by number; missing numbers count as 0 ("1.1.6" equals "1.1.6.0", "1.1.10" is above
// "1.1.9"). -1, 0 or 1. When either isn't a version, *ok is false and the answer is 0.
int compareVersions(const QString& a, const QString& b, bool* ok = nullptr);

// True only when both are versions and a is below b. Never true for text that isn't a version.
bool versionLess(const QString& a, const QString& b);

// D6 (security 01:25:43): the package number both platforms compare, 1.1.(100 x patch + build): "1.1.5.3" ->
// "1.1.503", "1.1.6" -> "1.1.600". The Mac's CFBundleVersion (three integers, as Apple asks; Sparkle compares it) and
// the Windows package's version; Settings still shows "1.1.5.3". Empty when the text isn't a version or its 4th number
// is 100 or more (qa's note: the mapping breaks there). Never a SemVer pre-release or build suffix.
QString packageVersion(const QString& version);

// #514: where a Mac Darkride sits, for the updater. It can update itself only when its .app is on this Mac's own disk
// (not a disk image or another volume under /Volumes/), not translocated (still where it was downloaded, run in place),
// and in a folder this account can write. The kinds are told apart because the advice differs: dragging into
// Applications helps the first two, not the third (an administrator put it there, and this account can't change it).
enum class MacPlace { CanUpdate, NotInApplications, NoWriteAccess };
MacPlace macPlace(const QString& bundlePath, bool parentWritable);

} // namespace UpdaterCommon
