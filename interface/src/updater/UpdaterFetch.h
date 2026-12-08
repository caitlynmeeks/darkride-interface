//
//  UpdaterFetch.h
//  interface/src/updater
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

// The Windows updater's network half (1.1.5.3): one check of the signed feed, or one download of one signed file, on a
// thread of its own. Portable (QtCore, QtNetwork, OpenSSL's SHA-256; no Windows API), so tests/updater-fetch runs every
// row on the Mac against a local TLS server. It knows nothing about the Updater's states: UpdaterWin.cpp starts a job,
// sets its pause flag from the gate, and turns its Outcome into a state. Design: team/release/drafts/updater/
// WINDOWS-UPDATER-DESIGN-2.md (042bc126, read FINE by physics, performance and security on 12-07).
//
// Threads. A Job is made, driven and deleted on the main thread. Each Job makes one thread (QThread::LowPriority) and
// that thread makes its own network manager; both are gone when the job ends, so an idle updater holds no thread, no
// timer and no connection. The network, the size and redirect rules, the SHA-256, every file operation and the feed's
// signature check (UpdaterFeed::readFeed) run on the job's thread. The main thread only sets the pause flag (an atomic,
// no lock) and receives the outcome and the progress, each posted to it (never more than one progress a second).
// Log lines from the job's thread are events only (start, headers refused, paused, resumed, end), never per chunk.
//
// Pausing. While the flag is set nothing is taken from the reply, so the server's bytes back up through TCP (the read
// buffer stays at its size). Automatic downloads take at most 1 MB/s on a 100 ms tick (a token bucket: unused bytes
// carry over at most one tick's worth, each refill covers at most two ticks of time, and none comes for paused time,
// so a pause or a stall never ends in a burst). By-hand jobs and checks take bytes as
// they arrive (no tick); while paused they keep a 100 ms tick that exists only for the pause, so a resume always wakes
// the job (physics' N-b, performance's term). The flag is read before any byte is taken. The no-progress timeout is
// stopped while paused, and the time cap counts only unpaused time (security S1).
//
// Requests (security M1-M2, S3). Every URL is made here from the compiled host and checked again before the GET:
// https, the host exactly ours, the default port, no user info, no query, no fragment. A download takes the signed
// version and file name, never a URL. Headers set: User-Agent "Darkride/<version>", Accept-Encoding identity,
// Accept-Language * (Qt would otherwise send this computer's language). No cookies, no cache, HTTP/2 off, redirects
// manual (any 3xx is Refused), no answer to a 401 or 407, TLS errors end the job (never ignored).
//
// Resuming (security's terms a-h). Only a package (a signed size and SHA-256) ever resumes; a feed check never does.
// When a download's connection closes after its body began, everything the
// reply still holds is taken first (the pause and the cap still apply). If that is every signed byte, the download ends
// as any other (exact size, then the SHA-256). Otherwise, only after a close (RemoteHostClosed), the same made URL is
// checked again and asked for the rest: "Range: bytes=<taken>-", plus If-Range with the first reply's strong ETag. Only
// 206 with Content-Range exactly "bytes <taken>-<size-1>/<size>" (size = the signed size) and Content-Length exactly
// the rest is taken, into the same file and the same SHA-256; a 200 (the server won't resume) ends the job as Server,
// never a silent restart; any other Content-Range, length, encoding, a multipart body or a redirect is Refused. The
// resumed reply's ETag must equal the first one's when the first had a strong one (some hosts ignore If-Range), else
// Server. At most MAX_RESUMES; the running cap and the no-progress timer cover the whole download, resumes included.

#pragma once

#include <atomic>
#include <functional>

#include <QtCore/QByteArray>
#include <QtCore/QDateTime>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QUrl>

#include "UpdaterFeed.h"

// security S5: the test-only parts (a test host and an extra trust anchor) can never reach the app. The interface
// target always defines DARKRIDE_VULKAN_SETTING (0 or 1), and the updater's backend defines when it is on;
// tests/updater-fetch defines none of them.
#if defined(DARKRIDE_UPDATER_FETCH_TEST) && \
    (defined(DARKRIDE_UPDATER_BACKEND) || defined(DARKRIDE_UPDATER_VELOPACK) || defined(DARKRIDE_VULKAN_SETTING))
#error "DARKRIDE_UPDATER_FETCH_TEST is for tests/updater-fetch only, never the app"
#endif

class QThread;

namespace UpdaterFetch {

// The update host, compiled in (security M1). Feeds and packages come only from here.
inline constexpr const char* HOST = "updates.darkride.ai";

inline constexpr qint64 AUTOMATIC_BYTES_PER_SECOND = 1024 * 1024;  // P4
inline constexpr int TICK_MS = 100;
inline constexpr qint64 AUTOMATIC_TICK_BYTES = AUTOMATIC_BYTES_PER_SECOND * TICK_MS / 1000;
inline constexpr qint64 AUTOMATIC_READ_BUFFER = 256 * 1024;  // about 2 x rate x tick
inline constexpr qint64 BY_HAND_READ_BUFFER = 1024 * 1024;
inline constexpr qint64 TAKE_CHUNK = 64 * 1024;              // one read from the reply
inline constexpr int NO_PROGRESS_MS = 30 * 1000;             // no byte for this long while running = Server
inline constexpr qint64 CHECK_RUNNING_CAP_MS = 60 * 1000;    // a check's whole unpaused time
// A download's whole unpaused time: 30 minutes, plus the time the signed size takes at 16 KB/s. Only a server that
// trickles bytes reaches it; a slow but steady line finishes.
inline constexpr qint64 DOWNLOAD_RUNNING_CAP_BASE_MS = 30 * 60 * 1000;
inline constexpr qint64 DOWNLOAD_SLOWEST_BYTES_PER_SECOND = 16 * 1024;
// Free space needed beyond the signed size, so a download never fills the disk to its last byte.
inline constexpr qint64 FREE_SPACE_MARGIN = 64 * 1024 * 1024;
inline constexpr int PROGRESS_MS = 1000;                     // R4: at most one progress a second
// A download whose connection closes after its body began takes what it already received, then asks for the rest
// with a Range request, at most this many times (a close seen before Qt handed every byte over: Windows' TLS loses
// up to two read buffers' worth when the server closes first).
inline constexpr int MAX_RESUMES = 3;
// A resumed rest this small is let into memory whole (the read buffer grows to it): nothing is then left inside Qt's
// TLS socket when the server closes after its last byte, so that close can't cost the same bytes again (performance
// P1: a host that closes every connection at its end would otherwise risk every resume).
inline constexpr qint64 WHOLE_TAIL_BYTES = 1024 * 1024;

enum class Failure {
    None,
    Offline,  // no network: the host name didn't resolve, or there's no connection at all
    Server,   // an answer we couldn't use: not 200, a 401 or 407, a timeout, a dropped connection, a TLS error
    NoSpace,  // download only: not enough free space, or the file couldn't be written (UpdaterWin: DownloadServer,
              // with its own log line; never Refused; security 07:47)
    Refused   // the safety check: a URL or file name that isn't ours, a redirect, another Content-Encoding, a size
              // over the cap or not the signed one, a byte past the signed size, a short file, a different SHA-256
};

struct Outcome {
    Failure failure { Failure::None };
    QString why;               // the rule that decided, for the log line only (never a path, never a network value)
    UpdaterFeed::Result feed;  // a check whose failure is None: readFeed's answer (its own verdict may be Refused)
    qint64 bytes { 0 };        // bytes taken from the network (P8; a dropped download logs them as thrown away, N4)
    qint64 runningMs { 0 };    // unpaused time
    int resumes { 0 };         // downloads: Range requests made after a close (at most MAX_RESUMES)
};

#ifdef DARKRIDE_UPDATER_FETCH_TEST
// tests/updater-fetch only: its local TLS server and a fake free-space reader. The app has no such parameter.
struct TestEndpoint {
    QString host;           // e.g. "127.0.0.1"
    int port { -1 };
    QByteArray caPem;       // the test's own CA, added to the trusted ones
    std::function<qint64(const QString& folder)> freeSpace;  // empty: the real one
    QDateTime now;          // invalid: the real time (readFeed's expiry check)
};
#endif

struct CheckRequest {
    bool testChannel { false };  // the test feed's path (private/updater/testChannel, read once at start)
    QString runningVersion;      // this app's version, compiled in: the User-Agent's, and readFeed's
    QByteArray publicKey;        // the compiled Windows key (32 bytes)
    QString packId;              // the compiled package id (UpdaterFeed::packIdOk): the package's file name
    QString channel;             // "stable" or "test"
    QDateTime newestSeen;        // this channel's newest published time seen before (private/updater/newestSeen/...)
    bool byHand { false };       // for the log line only (a check is never rate capped)
#ifdef DARKRIDE_UPDATER_FETCH_TEST
    TestEndpoint test;
#endif
};

struct DownloadRequest {
    bool testChannel { false };
    QString runningVersion;
    QString version;             // the signed feed's version: the path's
    UpdaterFeed::File file;      // the signed name, size and SHA-256 (the name passed UpdaterFeed's exact-name rule)
    QString folder;              // the private folder UpdaterWin made and checked; nothing else is ever written
    bool byHand { false };       // true: no rate cap (still paused by the gate); false: 1 MB/s
#ifdef DARKRIDE_UPDATER_FETCH_TEST
    TestEndpoint test;
#endif
};

// The URL rules, used before every GET: https, the host exactly the given one (lower case), the given port (-1 is
// https' default; 443 written out is refused too, as it isn't the URL we make), no user name or password, no query, no
// fragment, a path with no dot segments, plain or encoded.
bool urlAllowed(const QUrl& url, const QString& host, int port);

// The addresses, made only here. testChannel adds "/test" in front (the feed spec).
QUrl feedUrl(const QString& host, int port, bool testChannel);
QUrl packageUrl(const QString& host, int port, bool testChannel, const QString& version, const QString& name);

// A signed file name may be used as a file name here only when it is one plain name: letters, digits, '.', '-', '_',
// not starting with '.', no "..", at most 128 characters (no '/', '\', ':', drive or device forms; windowsLab 07:44).
bool plainFileName(const QString& name);

// How a network error reads: Offline only for a host that didn't resolve or no network at all; anything else Server.
Failure failureForNetworkError(int qNetworkReplyError);

// security M5: before the hand-over, a staged file is hashed again: true only if it is a plain file (not a link) of
// exactly this size with exactly this SHA-256. Reads in pieces (never the whole file in memory). Blocking: call it
// on a worker thread.
bool fileMatches(const QString& path, qint64 size, const QByteArray& sha256);

class Worker;
class FetchThread;

// One check or one download. Make it on the main thread, start it once, delete it when its outcome came (deleteLater
// from the callback is fine). Deleting it earlier stops the job: its thread ends, and a half-written file is deleted.
class Job : public QObject {
public:
    explicit Job(QObject* parent = nullptr);
    ~Job() override;

    // Called on the main thread. onFinished: exactly once, unless the Job is deleted first. onProgress: bytes taken so
    // far, at most once a second, downloads only.
    std::function<void(const Outcome&)> onFinished;
    std::function<void(qint64 bytes)> onProgress;

    void startCheck(const CheckRequest& request);
    void startDownload(const DownloadRequest& request);

    // From the gate (main thread): while true, nothing is taken. Cheap: one atomic store, no call into the job's thread.
    void setPaused(bool paused);
    bool paused() const;

    // Read by the tests and the P8 lines; updated by the job's thread at its events and ticks only.
    qint64 bytesTaken() const;
    qint64 bytesBufferedAtLastLook() const;  // what the reply held unread at the last tick or read

private:
    friend class Worker;
    friend class FetchThread;
    void start(std::function<Worker*(Job*)> makeWorker);
    void deliver(const Outcome& outcome);
    void deliverProgress(qint64 bytes);

    FetchThread* _thread { nullptr };
    bool _started { false };
    bool _finished { false };
    std::atomic<bool> _paused { false };
    std::atomic<qint64> _taken { 0 };
    std::atomic<qint64> _buffered { 0 };
};

} // namespace UpdaterFetch
