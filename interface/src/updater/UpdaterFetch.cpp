//
//  UpdaterFetch.cpp
//  interface/src/updater
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "UpdaterFetch.h"

// security S5, again here: this file is in every interface build (src/*.cpp), so the guard in the header fires even
// where the updater is off.
#if defined(DARKRIDE_UPDATER_FETCH_TEST) && \
    (defined(DARKRIDE_UPDATER_BACKEND) || defined(DARKRIDE_UPDATER_VELOPACK) || defined(DARKRIDE_VULKAN_SETTING))
#error "DARKRIDE_UPDATER_FETCH_TEST is for tests/updater-fetch only, never the app"
#endif

#ifdef DARKRIDE_UPDATER_FEED // the Windows app and tests/updater-fetch only (CMake); nothing in other builds

#include <algorithm>
#include <chrono>
#include <limits>
#include <memory>

#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QLoggingCategory>
#include <QtCore/QRegularExpression>
#include <QtCore/QStorageInfo>
#include <QtCore/QThread>
#include <QtCore/QTimer>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkCookie>
#include <QtNetwork/QNetworkCookieJar>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>
#include <QtNetwork/QSslCertificate>
#include <QtNetwork/QSslConfiguration>
#include <QtNetwork/QSslError>

#include <openssl/evp.h>

#include "UpdaterCommon.h"

Q_LOGGING_CATEGORY(updaterFetchLog, "darkride.updater")

namespace UpdaterFetch {

namespace {

// No cookie is ever sent or kept (security M2), on top of the requests' Manual cookie attributes.
class NoCookies : public QNetworkCookieJar {
public:
    using QNetworkCookieJar::QNetworkCookieJar;
    QList<QNetworkCookie> cookiesForUrl(const QUrl&) const override { return {}; }
    bool setCookiesFromUrl(const QList<QNetworkCookie>&, const QUrl&) override { return false; }
};

QUrl makeUrl(const QString& host, int port, const QString& path) {
    QUrl url;
    url.setScheme(QStringLiteral("https"));
    url.setHost(host);
    if (port != -1) {
        url.setPort(port);
    }
    url.setPath(path, QUrl::DecodedMode);
    return url;
}

QString prefix(bool testChannel) {
    return testChannel ? QStringLiteral("/test") : QString();
}

// A strong entity tag as HTTP writes it: a quoted string of visible characters (no quote, no space, no control
// character), at most 128 bytes in all. Only such a tag is ever sent back (If-Range); a weak W/ tag or odd bytes never.
bool strongETag(const QByteArray& tag) {
    if (tag.size() < 2 || tag.size() > 128 || tag.front() != '"' || tag.back() != '"') {
        return false;
    }
    for (qsizetype i = 1; i < tag.size() - 1; ++i) {
        const auto c = static_cast<unsigned char>(tag[i]);
        if (c == '"' || c < 0x21 || c > 0x7E) {
            return false;
        }
    }
    return true;
}

} // namespace

// SHA-256 as bytes arrive, never a second pass (P3).
class FetchSha256 {
public:
    FetchSha256() : _ctx(EVP_MD_CTX_new()) { _good = _ctx && EVP_DigestInit_ex(_ctx, EVP_sha256(), nullptr) == 1; }
    ~FetchSha256() { EVP_MD_CTX_free(_ctx); }
    FetchSha256(const FetchSha256&) = delete;
    FetchSha256& operator=(const FetchSha256&) = delete;
    void add(const char* data, qint64 size) {
        _good = _good && EVP_DigestUpdate(_ctx, data, size_t(size)) == 1;
    }
    // Empty when anything failed.
    QByteArray result() {
        QByteArray digest(32, '\0');
        unsigned int length = 0;
        if (!_good || EVP_DigestFinal_ex(_ctx, reinterpret_cast<unsigned char*>(digest.data()), &length) != 1 ||
            length != 32) {
            return QByteArray();
        }
        _good = false;   // once only
        return digest;
    }

private:
    EVP_MD_CTX* _ctx;
    bool _good { false };
};

bool urlAllowed(const QUrl& url, const QString& host, int port) {
    if (!url.isValid() || url.scheme() != QLatin1String("https") || host.isEmpty() ||
        url.host(QUrl::FullyEncoded) != host || url.port() != port || !url.userInfo().isEmpty() ||
        url.hasQuery() || url.hasFragment()) {
        return false;
    }
    const QString path = url.path(QUrl::FullyEncoded);
    if (!path.startsWith(QLatin1Char('/'))) {
        return false;
    }
    const QStringList segments = path.mid(1).split(QLatin1Char('/'));
    for (const QString& segment : segments) {
        const QString decoded = QUrl::fromPercentEncoding(segment.toLatin1());
        if (decoded.isEmpty() || decoded == QLatin1String(".") || decoded == QLatin1String("..") ||
            decoded.contains(QLatin1Char('/')) || decoded.contains(QLatin1Char('\\'))) {
            return false;
        }
    }
    return true;
}

QUrl feedUrl(const QString& host, int port, bool testChannel) {
    return makeUrl(host, port, prefix(testChannel) + QStringLiteral("/win/stable/feed.json"));
}

QUrl packageUrl(const QString& host, int port, bool testChannel, const QString& version, const QString& name) {
    return makeUrl(host, port, prefix(testChannel) + QStringLiteral("/packages/%1/win/%2").arg(version, name));
}

bool plainFileName(const QString& name) {
    static const QRegularExpression SHAPE(QStringLiteral("^[A-Za-z0-9_][A-Za-z0-9._-]{0,127}$"));
    if (!SHAPE.match(name).hasMatch() || name.contains(QLatin1String("..")) || name.endsWith(QLatin1Char('.'))) {
        return false;
    }
    // Windows' device names, with any extension (CON, NUL.txt, COM1.json)
    static const QRegularExpression DEVICE(QStringLiteral("^(CON|PRN|AUX|NUL|COM[0-9]|LPT[0-9])(\\..*)?$"),
                                           QRegularExpression::CaseInsensitiveOption);
    return !DEVICE.match(name).hasMatch();
}

Failure failureForNetworkError(int error) {
    switch (QNetworkReply::NetworkError(error)) {
        case QNetworkReply::NoError:
            return Failure::None;
        case QNetworkReply::HostNotFoundError:
        case QNetworkReply::TemporaryNetworkFailureError:
        case QNetworkReply::NetworkSessionFailedError:
            return Failure::Offline;
        default:
            return Failure::Server;
    }
}

bool fileMatches(const QString& path, qint64 size, const QByteArray& sha256) {
    const QFileInfo info(path);
    if (!info.exists() || info.isSymLink() || !info.isFile() || info.size() != size || sha256.size() != 32) {
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    FetchSha256 hash;
    qint64 total = 0;
    QByteArray buffer(256 * 1024, Qt::Uninitialized);
    for (;;) {
        const qint64 n = file.read(buffer.data(), buffer.size());
        if (n < 0) {
            return false;
        }
        if (n == 0) {
            break;
        }
        total += n;
        if (total > size) {
            return false;
        }
        hash.add(buffer.constData(), n);
    }
    return total == size && hash.result() == sha256;
}

// One job's work, on the job's own thread: made in FetchThread::run, deleted there after its event loop ends.
class Worker : public QObject {
public:
    enum class Kind { Check, Download };

    Worker(Job* job, const CheckRequest& check) : _job(job), _kind(Kind::Check), _check(check) {
        _byHand = check.byHand;
        _capped = false;   // one small file: never capped, still paused by the gate
        _runningCap = CHECK_RUNNING_CAP_MS;
        _runningVersion = check.runningVersion;
        _testChannel = check.testChannel;
#ifdef DARKRIDE_UPDATER_FETCH_TEST
        _test = check.test;
#endif
    }

    Worker(Job* job, const DownloadRequest& download) : _job(job), _kind(Kind::Download), _download(download) {
        _byHand = download.byHand;
        _capped = !download.byHand;
        const qint64 size = std::max<qint64>(download.file.size, 0);
        _runningCap = DOWNLOAD_RUNNING_CAP_BASE_MS + size * 1000 / DOWNLOAD_SLOWEST_BYTES_PER_SECOND;
        _runningVersion = download.runningVersion;
        _testChannel = download.testChannel;
#ifdef DARKRIDE_UPDATER_FETCH_TEST
        _test = download.test;
#endif
    }

    ~Worker() override {
        // Stopped before its end (the Job was deleted): drop the reply quietly and the half-written file.
        dropReply();
        if (_file.isOpen()) {
            _file.close();
        }
        if (_kind == Kind::Download && !_partPath.isEmpty() && !_renamed) {
            QFile::remove(_partPath);
        }
    }

    bool takeOutcome(Outcome* outcome) {
        if (!_hasOutcome) {
            return false;
        }
        *outcome = _outcome;
        return true;
    }

    void begin() {
        _runningClock.start();   // first: an early failure reads them too
        _stretchClock.start();
        _refillClock.start();
        _progressClock.start();
        QString host = QString::fromLatin1(HOST);
        int port = -1;
#ifdef DARKRIDE_UPDATER_FETCH_TEST
        host = _test.host;
        port = _test.port;
#endif
        _host = host;   // a resume checks the URL against these again
        _port = port;
        if (_kind == Kind::Check) {
            _url = feedUrl(host, port, _testChannel);
        } else {
            const UpdaterFeed::File& f = _download.file;
            if (!UpdaterCommon::parseVersion(_download.version, nullptr)) {
                return fail(Failure::Refused, QStringLiteral("version"));
            }
            if (!plainFileName(f.name)) {
                return fail(Failure::Refused, QStringLiteral("file name"));
            }
            if (f.size < 1 || f.size > UpdaterFeed::MAX_PACKAGE_BYTES || f.sha256.size() != 32) {
                return fail(Failure::Refused, QStringLiteral("signed size or sha256"));
            }
            _url = packageUrl(host, port, _testChannel, _download.version, f.name);
            if (!prepareFile()) {
                return;
            }
        }
        // Made here, so checked here too (security M1): nothing else is ever fetched.
        if (!urlAllowed(_url, host, port)) {
            return fail(Failure::Refused, QStringLiteral("url"));
        }

        _manager = new QNetworkAccessManager(this);
        _manager->setRedirectPolicy(QNetworkRequest::ManualRedirectPolicy);
        _manager->setCookieJar(new NoCookies(_manager));
        // No answer to a 401 or 407 is ever given: authenticationRequired and proxyAuthenticationRequired stay
        // unconnected, so Qt ends such a reply with an error (Server).

        _tick = new QTimer(this);   // coarse (the default): the bucket below absorbs a late tick
        _tick->setInterval(TICK_MS);
        connect(_tick, &QTimer::timeout, this, [this] { onTick(); });
        _noProgress = new QTimer(this);
        _noProgress->setSingleShot(true);
        _noProgress->setInterval(NO_PROGRESS_MS);
        connect(_noProgress, &QTimer::timeout, this, [this] { onNoProgress(); });

        const QString what = _kind == Kind::Check ? QStringLiteral("check start")
                                                  : QStringLiteral("download start %1").arg(_download.file.name);
        qCInfo(updaterFetchLog).noquote() << what << (_byHand ? "(by hand)" : "(automatic)")
            << QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);

        sendGet();

        _refillClock.restart();
        _tokens = AUTOMATIC_TICK_BYTES;
        _noProgress->start();
        if (_capped) {
            _tick->start();
        }
        pausedNow();   // a job started while the gate is closed waits from its first byte
    }

private:
    // The one GET, first or a resume (security's terms a-c): the made URL (checked before every GET), the same
    // headers and TLS. A resume adds Range from the bytes taken and If-Range with the first reply's strong ETag.
    void sendGet() {
        QNetworkRequest request(_url);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);   // perf M3, sec M3
        request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
        // No cache: the manager has none (and the attributes would only add request headers).
        request.setRawHeader("User-Agent", "Darkride/" + _runningVersion.toLatin1());
        request.setRawHeader("Accept-Encoding", "identity");
        request.setRawHeader("Accept-Language", "*");
        if (_resumeFrom > 0) {
            request.setRawHeader("Range", "bytes=" + QByteArray::number(_resumeFrom) + "-");
            if (!_etag.isEmpty()) {
                request.setRawHeader("If-Range", _etag);   // only a checked strong tag (strongETag)
            }
        }
        // Our own timers decide (they stop while paused); Qt's transfer timeout would fire during a pause.
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
        request.setTransferTimeout(std::chrono::milliseconds::zero());
#else
        request.setTransferTimeout(0);
#endif
        QSslConfiguration ssl = QSslConfiguration::defaultConfiguration();
        ssl.setProtocol(QSsl::TlsV1_2OrLater);
        ssl.setPeerVerifyMode(QSslSocket::VerifyPeer);
#ifdef DARKRIDE_UPDATER_FETCH_TEST
        for (const QSslCertificate& ca : QSslCertificate::fromData(_test.caPem, QSsl::Pem)) {
            ssl.addCaCertificate(ca);
        }
#endif
        request.setSslConfiguration(ssl);

        qint64 buffer =
            _kind == Kind::Check ? AUTOMATIC_READ_BUFFER : (_capped ? AUTOMATIC_READ_BUFFER : BY_HAND_READ_BUFFER);
        if (_resumeFrom > 0 && _download.file.size - _resumeFrom <= WHOLE_TAIL_BYTES) {
            buffer = std::max(buffer, _download.file.size - _resumeFrom);   // the whole rest (performance P1)
        }
        _reply = _manager->get(request);
        _reply->setReadBufferSize(buffer);
        connect(_reply, &QNetworkReply::metaDataChanged, this, [this] { onHeaders(); });
        connect(_reply, &QNetworkReply::readyRead, this, [this] { onReadyRead(); });
        connect(_reply, &QNetworkReply::finished, this, [this] { onReplyFinished(); });
        connect(_reply, &QNetworkReply::sslErrors, this, [this](const QList<QSslError>& errors) { onSslErrors(errors); });
    }

    bool prepareFile() {
        const UpdaterFeed::File& f = _download.file;
        const QString folder = _download.folder;
        if (folder.isEmpty() || !QFileInfo(folder).isDir()) {
            fail(Failure::NoSpace, QStringLiteral("the update folder is missing"));
            return false;
        }
        qint64 available = -1;
#ifdef DARKRIDE_UPDATER_FETCH_TEST
        if (_test.freeSpace) {
            available = _test.freeSpace(folder);
        } else
#endif
        {
            available = QStorageInfo(folder).bytesAvailable();
        }
        if (available < f.size + FREE_SPACE_MARGIN) {   // perf N5: a plain failure, before any byte
            fail(Failure::NoSpace, QStringLiteral("not enough free space"));
            return false;
        }
        const QDir dir(folder);
        _partPath = dir.filePath(f.name + QStringLiteral(".part"));
        _finalPath = dir.filePath(f.name);
        // Leftovers from an earlier run go first (a link is removed, never followed).
        for (const QString& old : { _partPath, _finalPath }) {
            if (QFileInfo(old).exists() || QFileInfo(old).isSymLink()) {
                if (!QFile::remove(old)) {
                    _partPath.clear();   // not ours to delete at the end
                    fail(Failure::NoSpace, QStringLiteral("a leftover file can't be removed"));
                    return false;
                }
            }
        }
        _file.setFileName(_partPath);
        // NewOnly: O_EXCL here, CREATE_NEW on Windows (never an existing file, never through a link).
        if (!_file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            _partPath.clear();
            fail(Failure::NoSpace, QStringLiteral("the file can't be made"));
            return false;
        }
        _sha = std::make_unique<FetchSha256>();
        return true;
    }

    // The flag is read here, before any byte is taken (physics N-b). Entering or leaving a pause happens only here.
    bool pausedNow() {
        const bool paused = _job->_paused.load(std::memory_order_relaxed);
        if (paused && !_pausedHere) {
            _pausedHere = true;
            _runningMsBefore += _runningClock.elapsed();
            _noProgress->stop();
            if (!_capped) {
                _tick->start();   // exists only for the pause: it is what notices the resume
            }
            qCInfo(updaterFetchLog).noquote() << "paused:" << (_taken - _stretchBytes) << "bytes in"
                                              << _stretchClock.elapsed() << "ms since the start or the last resume";
        } else if (!paused && _pausedHere) {
            _pausedHere = false;
            _runningClock.restart();
            _stretchClock.restart();
            _stretchBytes = _taken;
            _refillClock.restart();             // no tokens for the paused time:
            _tokens = AUTOMATIC_TICK_BYTES;     // one tick's bytes at the resume, never more (no burst)
            if (!_done) {
                _noProgress->start();
            }
            if (!_capped) {
                _tick->stop();
            }
            qCInfo(updaterFetchLog).noquote() << "resumed after" << _taken << "bytes";
        }
        return paused;
    }

    qint64 runningMsNow() const {
        return _runningMsBefore + (_pausedHere ? 0 : _runningClock.elapsed());
    }

    void sampleBuffered() {
        if (_reply) {
            _job->_buffered.store(_reply->bytesAvailable(), std::memory_order_relaxed);
        }
    }

    void onTick() {
        if (_done) {
            return;
        }
        pump();
    }

    void onNoProgress() {
        if (_done || pausedNow()) {
            return;   // a pause noticed only now: its timer is stopped, nothing failed
        }
        fail(Failure::Server, QStringLiteral("no byte for 30 s"));
    }

    void onSslErrors(const QList<QSslError>& errors) {
        if (_done) {
            return;
        }
        QStringList codes;
        for (const QSslError& e : errors) {
            codes << QString::number(int(e.error()));
        }
        fail(Failure::Server, QStringLiteral("TLS error %1").arg(codes.join(QLatin1Char(','))));   // never ignored
    }

    void onHeaders() {
        if (_done || _headersSeen || !_reply) {
            return;
        }
        _headersSeen = true;
        const int status = _reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (_reply->url() != _url) {
            return fail(Failure::Refused, QStringLiteral("the reply's URL isn't the request's"));
        }
        if (status >= 300 && status < 400) {
            return fail(Failure::Refused, QStringLiteral("redirect (%1)").arg(status));
        }
        if (_resumeFrom > 0) {
            if (status == 200) {   // the server sends the whole file again: never taken (no silent restart)
                return fail(Failure::Server, QStringLiteral("the server would not resume (200 to a Range request)") +
                                                 thrownAway());
            }
            if (status != 206) {
                return fail(Failure::Server, QStringLiteral("status %1 to a Range request").arg(status) + thrownAway());
            }
        } else if (status != 200) {
            return fail(Failure::Server, QStringLiteral("status %1").arg(status));
        }
        const QByteArray encoding = _reply->rawHeader("Content-Encoding").trimmed().toLower();
        if (!encoding.isEmpty() && encoding != "identity") {
            return fail(Failure::Refused, QStringLiteral("content-encoding"));
        }
        const QVariant lengthHeader = _reply->header(QNetworkRequest::ContentLengthHeader);
        if (_resumeFrom > 0) {
            // security (b): the range is exactly the one asked for, against the SIGNED size (a string built from our
            // own numbers: no sign, space, leading zero or overflow can match); the length exactly the rest; one part.
            const qint64 size = _download.file.size;
            const QByteArray wanted = "bytes " + QByteArray::number(_resumeFrom) + "-" + QByteArray::number(size - 1) +
                                      "/" + QByteArray::number(size);
            if (_reply->rawHeader("Content-Type").trimmed().toLower().startsWith("multipart/")) {
                return fail(Failure::Refused, QStringLiteral("a multipart answer to a Range request"));
            }
            if (_reply->rawHeader("Content-Range").trimmed() != wanted) {
                return fail(Failure::Refused, QStringLiteral("content-range"));
            }
            if (!lengthHeader.isValid() || lengthHeader.toLongLong() != size - _resumeFrom) {
                return fail(Failure::Refused, QStringLiteral("length of the resumed part"));
            }
            // Some hosts ignore If-Range (our updates host did, metaverse 12-08): the tag is compared here too, so
            // bytes of a file that changed between connections are never joined to the first ones.
            if (!_etag.isEmpty() && _reply->rawHeader("ETag").trimmed() != _etag) {
                return fail(Failure::Server, QStringLiteral("the file changed between connections (ETag)") +
                                                 thrownAway());
            }
            return pump();
        }
        const QByteArray etag = _reply->rawHeader("ETag").trimmed();
        if (_kind == Kind::Download && strongETag(etag)) {
            _etag = etag;   // sent back as If-Range by a resume, so a changed file is never joined to this one
        }
        if (lengthHeader.isValid()) {
            const qint64 length = lengthHeader.toLongLong();
            if (_kind == Kind::Check && length > UpdaterFeed::MAX_FEED_BYTES) {
                return fail(Failure::Refused, QStringLiteral("feed over 256 KB (its length)"));
            }
            if (_kind == Kind::Download && length > _download.file.size) {
                return fail(Failure::Refused, QStringLiteral("length over the signed size"));
            }
            if (_kind == Kind::Download && length < _download.file.size) {
                return fail(Failure::Refused, QStringLiteral("length under the signed size"));
            }
        }
        pump();
    }

    void onReadyRead() {
        if (_done) {
            return;
        }
        if (_capped) {
            sampleBuffered();   // the tick takes the bytes
            return;
        }
        pump();
    }

    void onReplyFinished() {
        if (_done || !_reply) {
            return;
        }
        _replyEnded = true;
        const QNetworkReply::NetworkError error = _reply->error();
        if (error != QNetworkReply::NoError) {
            const int status = _reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status >= 300 && status < 400) {
                return fail(Failure::Refused, QStringLiteral("redirect (%1)").arg(status));
            }
            _replyError = int(error);
            _replyStatus = status;
            if (_kind == Kind::Download && _headersSeen) {
                // The body had begun: what the reply still holds was received already, so it is taken first (the
                // pause and the cap still apply); afterReplyEnd decides once nothing is left.
                return pump();
            }
            return failNetwork();
        }
        if (!_headersSeen) {
            onHeaders();
        }
        if (!_done) {
            pump();   // what is still buffered; completes when nothing is left (or at the resume)
        }
    }

    // The reply ended and everything it held is taken (never while paused: pump's end check).
    void afterReplyEnd() {
        if (_replyError == QNetworkReply::NoError) {
            return complete();
        }
        // A download's connection ended with an error after its body began (a check's error never gets here:
        // onReplyFinished fails it at once).
        if (_kind == Kind::Download && _taken == _download.file.size) {
            return complete();   // every signed byte came before the error: the size and the SHA-256 decide
        }
        // security (h): only a package resumes, as only it has a signed size and SHA-256 to catch a splice (begin()
        // refuses a download without them); a feed check never does.
        const bool signedPackage =
            _kind == Kind::Download && _download.file.size > 0 && _download.file.sha256.size() == 32;
        if (signedPackage && _replyError == QNetworkReply::RemoteHostClosedError && _taken > 0 &&
            _resumes < MAX_RESUMES) {
            return resume();
        }
        failNetwork();
    }

    // The rest of the signed file, from the same made URL (security's terms a-f): same file, same SHA-256 state, same
    // running cap and no-progress timer (one time budget for the whole download).
    void resume() {
        ++_resumes;
        _resumeFrom = _taken;
        qCInfo(updaterFetchLog).noquote() << "the connection closed after" << _taken << "of" << _download.file.size
                                          << "bytes: resume" << _resumes << "of" << MAX_RESUMES;
        if (!urlAllowed(_url, _host, _port)) {
            return fail(Failure::Refused, QStringLiteral("url"));
        }
        QNetworkReply* old = _reply;
        _reply = nullptr;
        QObject::disconnect(old, nullptr, this, nullptr);
        old->abort();
        old->deleteLater();
        _headersSeen = false;
        _replyEnded = false;
        _replyError = QNetworkReply::NoError;
        _replyStatus = 0;
        sendGet();
    }

    void failNetwork() {
        QString why = QStringLiteral("network error %1").arg(_replyError);
        if (_replyStatus != 0) {
            why += QStringLiteral(", status %1").arg(_replyStatus);
        }
        if (_resumes > 0) {
            why += QStringLiteral(", after %1 resume(s)").arg(_resumes);
        }
        fail(failureForNetworkError(_replyError), why + thrownAway());
    }

    QString thrownAway() const {   // N4
        return _kind == Kind::Download && _taken > 0
                   ? QStringLiteral(", %1 bytes thrown away (the next check starts again)").arg(_taken)
                   : QString();
    }

    // The one place bytes are taken.
    void pump() {
        if (_done || !_reply) {
            return;
        }
        if (pausedNow()) {
            sampleBuffered();
            return;
        }
        if (!_headersSeen) {
            return;
        }
        qint64 allowance = std::numeric_limits<qint64>::max();
        if (_capped) {
            // Unused bytes carry over at most one tick; the refill covers the time since the last one, at most two
            // ticks (a late tick, e.g. Windows' 15.6 ms timer, still gets its due; a stall never becomes a burst).
            const qint64 elapsed = std::min<qint64>(_refillClock.restart(), 2 * TICK_MS);
            _tokens = std::min(_tokens, AUTOMATIC_TICK_BYTES) + elapsed * AUTOMATIC_BYTES_PER_SECOND / 1000;
            allowance = _tokens;
        }
        while (allowance > 0) {
            if (_job->_paused.load(std::memory_order_relaxed)) {
                pausedNow();
                break;
            }
            const qint64 available = _reply->bytesAvailable();
            if (available <= 0) {
                break;
            }
            const QByteArray chunk = _reply->read(std::min({ available, allowance, TAKE_CHUNK }));
            if (chunk.isEmpty()) {
                break;
            }
            allowance -= chunk.size();
            if (_capped) {
                _tokens -= chunk.size();
            }
            if (!take(chunk)) {
                return;
            }
        }
        sampleBuffered();
        if (!_done && _replyEnded && !_pausedHere && _reply->bytesAvailable() == 0) {
            afterReplyEnd();
        }
    }

    bool take(const QByteArray& chunk) {
        const qint64 size = chunk.size();
        _taken += size;
        _job->_taken.store(_taken, std::memory_order_relaxed);
        if (_noProgress->remainingTime() < NO_PROGRESS_MS - 1000) {
            _noProgress->start();   // re-armed at most once a second, not per chunk
        }
        if (runningMsNow() > _runningCap) {
            fail(Failure::Server, QStringLiteral("over the time cap"));
            return false;
        }
        if (_kind == Kind::Check) {
            if (_feedBytes.size() + size > UpdaterFeed::MAX_FEED_BYTES) {
                fail(Failure::Refused, QStringLiteral("feed over 256 KB"));   // m4: before anything is parsed
                return false;
            }
            _feedBytes.append(chunk);
            return true;
        }
        if (_taken > _download.file.size) {
            fail(Failure::Refused, QStringLiteral("a byte past the signed size"));
            return false;
        }
        _sha->add(chunk.constData(), size);
        if (_file.write(chunk) != size) {
            fail(Failure::NoSpace, QStringLiteral("the file can't be written"));
            return false;
        }
        if (_progressClock.elapsed() >= PROGRESS_MS) {
            _progressClock.restart();
            Job* job = _job;
            const qint64 bytes = _taken;
            QMetaObject::invokeMethod(job, [job, bytes] { job->deliverProgress(bytes); }, Qt::QueuedConnection);
        }
        return true;
    }

    // Every byte is in and the reply ended without an error.
    void complete() {
        if (_kind == Kind::Check) {
            Outcome outcome;
            QDateTime now = QDateTime::currentDateTimeUtc();
#ifdef DARKRIDE_UPDATER_FETCH_TEST
            if (_test.now.isValid()) {
                now = _test.now;
            }
#endif
            // The signature check runs here, on this thread (physics 2, performance M2).
            outcome.feed = UpdaterFeed::readFeed(_feedBytes, _check.publicKey, _check.packId, _check.channel,
                                                 _check.newestSeen, now, _check.runningVersion);
            outcome.why = outcome.feed.why;
            return finish(outcome);
        }
        if (_taken != _download.file.size) {
            return fail(Failure::Refused, QStringLiteral("short file"));
        }
        const QByteArray digest = _sha->result();
        if (digest.isEmpty() || digest != _download.file.sha256) {
            return fail(Failure::Refused, QStringLiteral("sha256"));
        }
        if (!_file.flush()) {   // the one flush, before the rename (perf N5)
            return fail(Failure::NoSpace, QStringLiteral("the file can't be written"));
        }
        _file.close();
        if (!QFile::rename(_partPath, _finalPath)) {
            return fail(Failure::NoSpace, QStringLiteral("the file can't be renamed"));
        }
        _renamed = true;
        Outcome outcome;
        outcome.why = QStringLiteral("verified");
        finish(outcome);
    }

    void fail(Failure failure, const QString& why) {
        Outcome outcome;
        outcome.failure = failure;
        outcome.why = why;
        finish(outcome);
    }

    void dropReply() {
        if (_reply) {
            QObject::disconnect(_reply, nullptr, this, nullptr);
            _reply->abort();
        }
    }

    void finish(Outcome outcome) {
        if (_done) {
            return;
        }
        _done = true;
        outcome.bytes = _taken;
        outcome.runningMs = runningMsNow();
        outcome.resumes = _resumes;
        if (_tick) {
            _tick->stop();
        }
        if (_noProgress) {
            _noProgress->stop();
        }
        dropReply();
        if (_file.isOpen()) {
            _file.close();
        }
        if (_kind == Kind::Download && !_partPath.isEmpty() && !_renamed) {
            QFile::remove(_partPath);
        }
        static const char* const NAMES[] = { "done", "offline", "server", "no space", "refused" };
        const QString what = _kind == Kind::Check ? QStringLiteral("check end:")
                                                  : QStringLiteral("download end %1:").arg(_download.file.name);
        qCInfo(updaterFetchLog).noquote() << what << NAMES[int(outcome.failure)] << QStringLiteral("(%1)").arg(outcome.why)
                                          << outcome.bytes << "bytes in" << outcome.runningMs << "ms running,"
                                          << outcome.resumes << "resume(s)"
                                          << QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
        _outcome = outcome;
        _hasOutcome = true;
        QThread::currentThread()->quit();   // FetchThread::run tears down, then posts the outcome
    }

    Job* const _job;
    const Kind _kind;
    CheckRequest _check;
    DownloadRequest _download;
#ifdef DARKRIDE_UPDATER_FETCH_TEST
    TestEndpoint _test;
#endif
    bool _byHand { false };
    bool _capped { false };
    bool _testChannel { false };
    QString _runningVersion;
    qint64 _runningCap { 0 };
    QUrl _url;
    QString _host;            // the URL rules' host and port, checked again before a resume
    int _port { -1 };

    QNetworkAccessManager* _manager { nullptr };
    QNetworkReply* _reply { nullptr };
    QTimer* _tick { nullptr };
    QTimer* _noProgress { nullptr };

    bool _headersSeen { false };
    bool _replyEnded { false };
    int _replyError { 0 };    // QNetworkReply::NetworkError of the reply that ended (0: none)
    int _replyStatus { 0 };
    bool _done { false };
    bool _pausedHere { false };
    int _resumes { 0 };
    qint64 _resumeFrom { 0 };  // 0: the first GET; else the Range start of the current one
    QByteArray _etag;          // the first reply's strong ETag, if it had one

    QElapsedTimer _runningClock;   // unpaused time = _runningMsBefore + this, while running
    qint64 _runningMsBefore { 0 };
    QElapsedTimer _stretchClock;   // P8: one stretch between a start or resume and a pause
    qint64 _stretchBytes { 0 };
    QElapsedTimer _refillClock;
    qint64 _tokens { 0 };
    QElapsedTimer _progressClock;
    qint64 _taken { 0 };

    QByteArray _feedBytes;
    QFile _file;
    QString _partPath;
    QString _finalPath;
    bool _renamed { false };
    std::unique_ptr<FetchSha256> _sha;

    Outcome _outcome;
    bool _hasOutcome { false };
};

// The job's thread: everything it makes is made and deleted inside run(), so when the outcome reaches the main thread
// the network manager is already gone.
class FetchThread : public QThread {
public:
    FetchThread(Job* job, std::function<Worker*(Job*)> make) : _job(job), _make(std::move(make)) {}

protected:
    void run() override {
        if (isInterruptionRequested()) {
            return;
        }
        std::unique_ptr<Worker> worker(_make(_job));
        Worker* w = worker.get();
        QMetaObject::invokeMethod(w, [w] { w->begin(); }, Qt::QueuedConnection);
        exec();
        Outcome outcome;
        const bool has = worker->takeOutcome(&outcome);
        worker.reset();
        if (has && !isInterruptionRequested()) {
            Job* job = _job;
            QMetaObject::invokeMethod(job, [job, outcome] { job->deliver(outcome); }, Qt::QueuedConnection);
        }
    }

private:
    Job* const _job;
    std::function<Worker*(Job*)> _make;
};

Job::Job(QObject* parent) : QObject(parent) {}

Job::~Job() {
    if (_thread) {
        _thread->requestInterruption();
        _thread->quit();
        _thread->wait();
        delete _thread;
    }
}

void Job::startCheck(const CheckRequest& request) {
    start([request](Job* job) { return new Worker(job, request); });
}

void Job::startDownload(const DownloadRequest& request) {
    start([request](Job* job) { return new Worker(job, request); });
}

void Job::start(std::function<Worker*(Job*)> makeWorker) {
    if (_started) {
        return;
    }
    _started = true;
    _thread = new FetchThread(this, std::move(makeWorker));
    _thread->setObjectName(QStringLiteral("Updater fetch"));
    _thread->start(QThread::LowPriority);
}

void Job::setPaused(bool paused) {
    _paused.store(paused, std::memory_order_relaxed);
}

bool Job::paused() const {
    return _paused.load(std::memory_order_relaxed);
}

qint64 Job::bytesTaken() const {
    return _taken.load(std::memory_order_relaxed);
}

qint64 Job::bytesBufferedAtLastLook() const {
    return _buffered.load(std::memory_order_relaxed);
}

void Job::deliver(const Outcome& outcome) {
    if (_finished) {
        return;
    }
    _finished = true;
    if (onFinished) {
        onFinished(outcome);   // may deleteLater() this Job; nothing here touches it after
    }
}

void Job::deliverProgress(qint64 bytes) {
    if (!_finished && onProgress) {
        onProgress(bytes);
    }
}

} // namespace UpdaterFetch

#endif // DARKRIDE_UPDATER_FEED
