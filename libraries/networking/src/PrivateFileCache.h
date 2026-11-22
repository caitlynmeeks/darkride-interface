//
//  PrivateFileCache.h
//  libraries/networking/src
//
//  Private files (our files host gives them only with the player's login) kept on disk for the account that downloaded
//  them, and handed out only on the files host's "not modified" to a request that carries that account's login.
//
//  Created by servers on 2026-11-20.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_PrivateFileCache_h
#define hifi_PrivateFileCache_h

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QUrl>

class QNetworkAccessManager;

/// A disk cache for each signed-in account, for the downloads made with the player's login from our own files host.
/// A copy is handed out only when the files host answers "not modified" to a request that carries the same account's
/// login: never on the copy's age, and never when the files host can't be reached or fails. The shared disk cache
/// never holds these answers (HTTPResourceRequest).
///
/// Off unless the app turns it on (enable): in the servers and agents a login download is neither kept nor answered
/// from any cache, as before.
///
///   <root>/install-salt                    the install's random value (mode 600)
///   <root>/<account key>/                  one account's copies (mode 700). The key is a hash of the account's id (the
///                                          metaverse's answer for the token in use) and the install's random value, so
///                                          the folder's name names no account
///   <root>/<account key>/<address hash>.pf one copy
///
/// The copies' suffix is not the shared disk cache's (.d), which counts and removes every .d file under its folder.
/// Each account's folder has a size limit (oldest use first out), and only the most recently used accounts' folders are
/// kept. The folders are the owner's only (or nothing is kept) and left out of the Mac's backups.
///
/// Every function is safe from any thread. The disk work is done on the cache's own thread, in the order asked
/// (writing and removing copies, a folder's first count, making room, removing folders), or outside the lock (reading
/// a copy); the lock guards a few fields only. On the caller's thread at a sign-out or a clearing: renaming folders
/// away, nothing more.
class PrivateFileCache {
public:
    struct Copy {
        QByteArray etag;          // the files host's validators, sent back as If-None-Match / If-Modified-Since
        QByteArray lastModified;
        QByteArray contentType;
        QByteArray body;          // as it is handed out (unpacked)
    };

    static const qint64 DEFAULT_ACCOUNT_LIMIT;  // 2 GB for each account
    static const int ACCOUNTS_KEPT;             // the most recently used accounts' folders; older ones go

    /// The app, once at its start: every account's folder goes under rootFolder. Nothing is read or made on disk until
    /// the first login download.
    static void enable(const QString& rootFolder, qint64 accountLimit = DEFAULT_ACCOUNT_LIMIT);
    static bool isEnabled();

    /// AccountManager: the metaverse answered the profile request that carried this login (an Authorization header
    /// value) with this account id. Downloads that carry this same login use that account's folder; any other login
    /// (another sign-in, a refreshed token until the profile is asked again) uses none.
    static void accountAnswered(const QString& accountID, const QByteArray& authorization);
    /// AccountManager's sign-out, the person's own or the metaverse ending the sign-in: that account's folder goes
    /// (every account's when none was named this session), and no download uses a folder until the next profile
    /// answer.
    static void signedOut();

    /// The account key for a download that carries this login, or empty: off, signed out, or the account not known for
    /// this login.
    static QString accountKeyFor(const QByteArray& authorization);

    static bool has(const QString& key, const QUrl& url);
    /// the kept copy's validators, without reading its body
    static bool validators(const QString& key, const QUrl& url, QByteArray& etag, QByteArray& lastModified);
    /// the kept copy, marked as just used (it goes last when the folder is past its size)
    static bool read(const QString& key, const QUrl& url, Copy& copy);
    /// Asked to be kept, on the cache's thread: only while `key` is the bound account's when asked, and dropped
    /// there if a sign-out, another account or a clearing comes first. False when it won't be kept.
    static bool write(const QString& key, const QUrl& url, const Copy& copy);
    static void remove(const QString& key, const QUrl& url);
    /// "Clear Disk Caches": every account's copies
    static void clearAll();

    /// This thread's network manager for login downloads, with no disk cache at all, so nothing Qt does on its own (a
    /// "not modified" or a server error answered from a stored copy) can hand out a private file. Made at the first
    /// login download on the thread.
    static QNetworkAccessManager& networkManager();

    /// The header a login download that may be kept sends (only those): the files host then answers a private file
    /// with "private, no-cache" and its validators instead of "no-store". A hint, not a wall: the sender holds the
    /// login.
    static const char* HINT_HEADER;

    /// the folder for one account's copies, for the tests
    static QString accountFolderForTests(const QString& key);
    /// the cache's own thread done with all the work asked so far, for the tests
    static void waitForWorkForTests();
};

#endif // hifi_PrivateFileCache_h
