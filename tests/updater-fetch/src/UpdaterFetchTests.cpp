//
//  UpdaterFetchTests.cpp
//  tests/updater-fetch/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

// The Windows updater's network half against a TLS server this test runs on 127.0.0.1 (OpenSSL, non-blocking, on a
// thread of its own). Each run makes its own CAs, certificates and feed key in memory and never saves them. Nothing
// leaves this computer.

#ifdef _WIN32
#include <winsock2.h>
#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")   // the test server's own socket calls (the record of how a connection ended)
#endif
#else
#include <cerrno>
#include <csignal>
#include <sys/ioctl.h>
#include <sys/socket.h>
#endif

#include "UpdaterFetchTests.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <thread>

#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QMap>
#include <QtCore/QTemporaryDir>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QSslSocket>
#include <QtTest/QtTest>

#include <openssl/bio.h>
#include <openssl/ec.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

#include "updater/UpdaterFetch.h"

QTEST_GUILESS_MAIN(UpdaterFetchTests)

using namespace UpdaterFetch;

namespace {

constexpr qint64 KiB = 1024;
constexpr qint64 MiB = 1024 * 1024;
const QString RUNNING = QStringLiteral("1.1.5.3");
const QString NUPKG = QStringLiteral("Darkride-1.1.504-full.nupkg");
const QDateTime NOW = QDateTime::fromString(QStringLiteral("2026-12-10T12:00:00Z"), Qt::ISODate);

void sleepMs(int ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

qint64 msSince(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
}

// ---- keys and certificates (memory only) ----

struct Cert {
    X509* cert { nullptr };
    EVP_PKEY* key { nullptr };
};

EVP_PKEY* makeEcKey() {
    EVP_PKEY* key = nullptr;
    EVP_PKEY_CTX* ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_EC, nullptr);
    if (ctx && EVP_PKEY_keygen_init(ctx) == 1 &&
        EVP_PKEY_CTX_set_ec_paramgen_curve_nid(ctx, NID_X9_62_prime256v1) == 1) {
        EVP_PKEY_keygen(ctx, &key);
    }
    EVP_PKEY_CTX_free(ctx);
    return key;
}

bool addExtension(X509* cert, X509* issuer, int nid, const char* value) {
    X509V3_CTX ctx;
    X509V3_set_ctx_nodb(&ctx);
    X509V3_set_ctx(&ctx, issuer, cert, nullptr, nullptr, 0);
    X509_EXTENSION* extension = X509V3_EXT_conf_nid(nullptr, &ctx, nid, value);
    if (!extension) {
        return false;
    }
    const bool good = X509_add_ext(cert, extension, -1) == 1;
    X509_EXTENSION_free(extension);
    return good;
}

// A CA (issuer null: self-signed) or a server certificate for subjectAltName, signed by issuer.
Cert makeCert(const char* commonName, const Cert* issuer, const char* subjectAltName) {
    static long serial = 1;
    Cert c;
    c.key = makeEcKey();
    c.cert = X509_new();
    if (!c.key || !c.cert) {
        return c;
    }
    const bool ca = issuer == nullptr;
    X509_set_version(c.cert, 2);
    ASN1_INTEGER_set(X509_get_serialNumber(c.cert), serial++);
    X509_gmtime_adj(X509_getm_notBefore(c.cert), -3600);
    X509_gmtime_adj(X509_getm_notAfter(c.cert), 7 * 24 * 3600);
    X509_set_pubkey(c.cert, c.key);
    X509_NAME* name = X509_get_subject_name(c.cert);
    X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char*>(commonName), -1, -1, 0);
    X509* issuerCert = ca ? c.cert : issuer->cert;
    X509_set_issuer_name(c.cert, X509_get_subject_name(issuerCert));
    bool good = addExtension(c.cert, issuerCert, NID_basic_constraints, ca ? "critical,CA:TRUE" : "critical,CA:FALSE") &&
                addExtension(c.cert, issuerCert, NID_key_usage,
                             ca ? "critical,keyCertSign,cRLSign" : "critical,digitalSignature") &&
                addExtension(c.cert, issuerCert, NID_subject_key_identifier, "hash");
    if (!ca) {
        good = good && addExtension(c.cert, issuerCert, NID_authority_key_identifier, "keyid:always") &&
               addExtension(c.cert, issuerCert, NID_ext_key_usage, "serverAuth") &&
               addExtension(c.cert, issuerCert, NID_subject_alt_name, subjectAltName);
    }
    if (!good || X509_sign(c.cert, ca ? c.key : issuer->key, EVP_sha256()) <= 0) {
        X509_free(c.cert);
        c.cert = nullptr;
    }
    return c;
}

void freeCert(Cert& c) {
    X509_free(c.cert);
    EVP_PKEY_free(c.key);
    c = Cert();
}

QByteArray pemOf(X509* cert) {
    BIO* bio = BIO_new(BIO_s_mem());
    PEM_write_bio_X509(bio, cert);
    char* data = nullptr;
    const long length = BIO_get_mem_data(bio, &data);
    QByteArray pem(data, int(length));
    BIO_free(bio);
    return pem;
}

Cert g_ca;              // trusted by the fetcher (the test endpoint's caPem)
Cert g_server;          // 127.0.0.1, from g_ca
Cert g_otherCa;         // trusted by nobody
Cert g_untrusted;       // 127.0.0.1, from g_otherCa
Cert g_wrongHost;       // other.invalid, from g_ca
QByteArray g_caPem;

// ---- the feed key (Ed25519, as UpdaterFeedTests) ----

EVP_PKEY* g_feedKey = nullptr;
EVP_PKEY* g_otherFeedKey = nullptr;

EVP_PKEY* makeEd25519() {
    EVP_PKEY* key = nullptr;
    EVP_PKEY_CTX* ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, nullptr);
    if (ctx && EVP_PKEY_keygen_init(ctx) == 1) {
        EVP_PKEY_keygen(ctx, &key);
    }
    EVP_PKEY_CTX_free(ctx);
    return key;
}

QByteArray rawPublicKey(EVP_PKEY* key) {
    QByteArray raw(32, '\0');
    size_t length = 32;
    EVP_PKEY_get_raw_public_key(key, reinterpret_cast<unsigned char*>(raw.data()), &length);
    return raw;
}

QByteArray signEd25519(EVP_PKEY* key, const QByteArray& message) {
    QByteArray signature(64, '\0');
    size_t length = 64;
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    EVP_DigestSignInit(ctx, nullptr, nullptr, nullptr, key);
    EVP_DigestSign(ctx, reinterpret_cast<unsigned char*>(signature.data()), &length,
                   reinterpret_cast<const unsigned char*>(message.constData()), size_t(message.size()));
    EVP_MD_CTX_free(ctx);
    return signature;
}

QByteArray feedSignedBy(EVP_PKEY* key) {
    const QString hashA(64, QLatin1Char('a'));
    const QString hashB(64, QLatin1Char('b'));
    const QJsonObject nupkg{ { "name", NUPKG }, { "size", 212345678.0 }, { "sha256", hashA } };
    const QJsonObject releases{ { "name", "releases.win.json" }, { "size", 812.0 }, { "sha256", hashB } };
    const QJsonObject payload{
        { "format", 1 },
        { "channel", "stable" },
        { "platform", "win-x64" },
        { "published", "2026-12-06T12:00:00Z" },
        { "expires", "2027-03-06T12:00:00Z" },
        { "stop", false },
        { "version", "1.1.5.4" },
        { "package", "1.1.504" },
        { "notes", "https://github.com/caitlynmeeks/darkride-interface/releases/tag/v1.1.5.4" },
        { "files", QJsonArray{ nupkg, releases } },
    };
    const QByteArray payloadBytes = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    const QJsonObject envelope{ { "format", 1 },
                                { "payload", QString::fromLatin1(payloadBytes.toBase64()) },
                                { "signature", QString::fromLatin1(signEd25519(key, payloadBytes).toBase64()) } };
    return QJsonDocument(envelope).toJson(QJsonDocument::Compact);
}

// Bytes that don't compress and differ by seed.
QByteArray content(qint64 size, quint64 seed) {
    QByteArray data(int(size), Qt::Uninitialized);
    quint64 x = seed * 0x9E3779B97F4A7C15ULL + 1;
    for (qint64 i = 0; i < size; ++i) {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        data[int(i)] = char(x);
    }
    return data;
}

QByteArray sha256(const QByteArray& data) {
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256);
}

// ---- the local TLS server ----

// The socket layer's last error, read right after a failed call (WSAGetLastError on Windows, errno elsewhere).
int socketErrorNow() {
#ifdef _WIN32
    return WSAGetLastError();
#else
    return errno;
#endif
}

bool wouldBlock(int socketError) {
#ifdef _WIN32
    return socketError == WSAEWOULDBLOCK;
#else
    return socketError == EAGAIN || socketError == EWOULDBLOCK;
#endif
}

// Bytes the client sent that the server has not read (a close with unread bytes is a reset, not a FIN); -1 unknown.
long unreadBytes(int fd) {
#ifdef _WIN32
    u_long n = 0;
    return ioctlsocket(SOCKET(fd), FIONREAD, &n) == 0 ? long(n) : -1;
#else
    int n = 0;
    return ioctl(fd, FIONREAD, &n) == 0 ? long(n) : -1;
#endif
}

struct Scenario {
    QByteArray status { "200 OK" };
    QByteArray body;
    bool sendLength { true };
    QList<QByteArray> headers;
    qint64 dropAfter { -1 };   // close without a TLS goodbye after this many body bytes (the length stays the full one)
    qint64 holdAfter { -1 };   // send this many body bytes, then wait for release()
    // After the last byte: Now = one close_notify try, then close (every row but two); KeepOpen = wait for the
    // client to close first; HalfClose = close_notify + FIN, then wait for the client to close.
    enum class Close { Now, KeepOpen, HalfClose } close { Close::Now };
    // Resume rows: honour "Range: bytes=N-" with a 206 (otherwise the whole file again, 200); drop only on the first
    // dropConnections connections (0: every one; dropAfter counts each connection's own body bytes); an ETag on every
    // answer (etagAfterFirst: another one after the first connection, a file that changed); one lie in a 206.
    bool honourRange { false };
    int dropConnections { 0 };
    QByteArray etag;
    QByteArray etagAfterFirst;
    enum class Lie { None, WrongStart, WrongTotal, LongerLength, Encoding, Multipart, Redirect } lie { Lie::None };
};

// How the server ended its last connection (names the side that ended a download early).
struct ServerEnd {
    qint64 sent { 0 };              // body bytes written on this connection
    qint64 of { 0 };                // body bytes the scenario meant to write
    qint64 from { 0 };              // the Range start this connection answered (0: the whole file)
    QByteArray how { "not served" };
    int sslError { 0 };             // SSL_get_error of the call that failed (0: none failed)
    unsigned long err { 0 };        // ERR_peek_last_error then
    int socketError { 0 };          // socketErrorNow() then
    int shutdownResult { 0 };       // SSL_shutdown's return (0 also when not tried)
    long unreadAtClose { -1 };      // unreadBytes() just before the close
    QByteArray clientEnd;           // KeepOpen / HalfClose: how the client's side ended
    qint64 ms { 0 };                // from the accept to the end

    QByteArray describe() const {
        char text[256] = { 0 };
        if (err != 0) {
            ERR_error_string_n(err, text, sizeof text);
        }
        QByteArray d = how + ", sent " + QByteArray::number(sent) + " of " + QByteArray::number(of) +
                       " body bytes in " + QByteArray::number(ms) + " ms";
        if (from > 0) {
            d += ", a 206 from " + QByteArray::number(from);
        }
        if (sslError != 0) {
            d += ", SSL_get_error " + QByteArray::number(sslError) + ", socket error " +
                 QByteArray::number(socketError) + ", ERR " + (err != 0 ? QByteArray(text) : QByteArray("none"));
        }
        d += ", SSL_shutdown " + QByteArray::number(shutdownResult) + ", unread at close " +
             QByteArray::number(qint64(unreadAtClose));
        if (!clientEnd.isEmpty()) {
            d += ", client " + clientEnd;
        }
        return d;
    }
};

class TlsServer {
public:
    TlsServer(const Cert& cert, const Scenario& scenario) : _scenario(scenario) {
        _ctx = SSL_CTX_new(TLS_server_method());
        if (!_ctx || SSL_CTX_set_min_proto_version(_ctx, TLS1_2_VERSION) != 1 ||
            SSL_CTX_use_certificate(_ctx, cert.cert) != 1 || SSL_CTX_use_PrivateKey(_ctx, cert.key) != 1) {
            return;
        }
        SSL_CTX_set_mode(_ctx, SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);
        BIO_ADDRINFO* addresses = nullptr;
        if (BIO_lookup_ex("127.0.0.1", "0", BIO_LOOKUP_SERVER, 0, SOCK_STREAM, 0, &addresses) != 1) {
            return;
        }
        _listen = BIO_socket(BIO_ADDRINFO_family(addresses), BIO_ADDRINFO_socktype(addresses),
                             BIO_ADDRINFO_protocol(addresses), 0);
        const bool listening =
            _listen != -1 && BIO_listen(_listen, BIO_ADDRINFO_address(addresses), BIO_SOCK_NONBLOCK) == 1;
        BIO_ADDRINFO_free(addresses);
        if (!listening) {
            return;
        }
        BIO_ADDR* address = BIO_ADDR_new();
        union BIO_sock_info_u info;
        info.addr = address;
        if (BIO_sock_info(_listen, BIO_SOCK_INFO_ADDRESS, &info) == 1) {
            char* service = BIO_ADDR_service_string(address, 1);
            if (service) {
                _port = QByteArray(service).toInt();
                OPENSSL_free(service);
            }
        }
        BIO_ADDR_free(address);
        if (_port > 0) {
            _thread = std::thread([this] { run(); });
        }
    }

    ~TlsServer() {
        _stop = true;
        if (_thread.joinable()) {
            _thread.join();
        }
        if (_listen != -1) {
            BIO_closesocket(_listen);
        }
        SSL_CTX_free(_ctx);
    }

    bool listening() const { return _port > 0; }
    int port() const { return _port; }
    void release() { _released = true; }
    qint64 bodySent() const { return _sent; }
    int requests() const { return _requests; }
    int connections() const { return _connections; }
    QByteArray lastRequest() const {
        std::lock_guard<std::mutex> lock(_mutex);
        return _lastRequest;
    }
    int served() const { return _served; }   // connections ended (end() describes the last one)
    ServerEnd end() const {
        std::lock_guard<std::mutex> lock(_mutex);
        return _end;
    }

private:
    void run() {
        while (!_stop) {
            const int fd = BIO_accept_ex(_listen, nullptr, 0);
            if (fd == -1) {
                ERR_clear_error();
                sleepMs(2);
                continue;
            }
            ++_connections;
            BIO_socket_nbio(fd, 1);
            serve(fd);
            BIO_closesocket(fd);
        }
    }

    // true: try the same call again (non-blocking I/O not ready); false: the connection is done
    bool again(SSL* ssl, int result) {
        const int socketError = socketErrorNow();   // first: the calls below may change it
        const int error = SSL_get_error(ssl, result);
        if ((error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE) && !_stop) {
            sleepMs(1);
            return true;
        }
        _failSslError = error;
        _failErr = ERR_peek_last_error();
        _failSocketError = socketError;
        return false;
    }

    // KeepOpen: read until the client ends the connection (or 20 s, or the test ends); says how it ended.
    QByteArray waitForClientClose(SSL* ssl) {
        const auto start = std::chrono::steady_clock::now();
        constexpr int READ_BYTES = 4096;
        char buffer[READ_BYTES];
        qint64 bytes = 0;
        while (!_stop && msSince(start) < 20000) {
            ERR_clear_error();
            const int result = SSL_read(ssl, buffer, READ_BYTES);
            if (result > 0) {
                bytes += result;
                continue;
            }
            const int socketError = socketErrorNow();
            const int error = SSL_get_error(ssl, result);
            if (error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE) {
                sleepMs(1);
                continue;
            }
            return "closed " + QByteArray::number(msSince(start)) + " ms after the last byte (SSL_read " +
                   QByteArray::number(result) + ", SSL_get_error " + QByteArray::number(error) + ", socket error " +
                   QByteArray::number(socketError) + ", " + QByteArray::number(bytes) + " bytes read)";
        }
        return _stop ? "still open when the test ended" : "still open 20 s after the last byte";
    }

    // HalfClose: our FIN after the close_notify, then raw reads until the client closes (or 20 s, or the test ends).
    QByteArray halfCloseAndWait(int fd) {
#ifdef _WIN32
        const SOCKET sock = SOCKET(fd);
        const int writeSide = SD_SEND;
#else
        const int sock = fd;
        const int writeSide = SHUT_WR;
#endif
        if (::shutdown(sock, writeSide) != 0) {
            return "not waited for: our FIN failed, socket error " + QByteArray::number(socketErrorNow());
        }
        const auto start = std::chrono::steady_clock::now();
        constexpr int READ_BYTES = 4096;
        char buffer[READ_BYTES];
        qint64 bytes = 0;
        while (!_stop && msSince(start) < 20000) {
            const int n = int(::recv(sock, buffer, READ_BYTES, 0));
            if (n > 0) {
                bytes += n;
                continue;
            }
            const int socketError = n < 0 ? socketErrorNow() : 0;
            if (n < 0 && wouldBlock(socketError)) {
                sleepMs(1);
                continue;
            }
            const QByteArray how =
                n == 0 ? QByteArray("closed (FIN) ")
                       : QByteArray("ended by socket error ") + QByteArray::number(socketError) + " ";
            return how + QByteArray::number(msSince(start)) + " ms after our FIN, " + QByteArray::number(bytes) +
                   " raw bytes read";
        }
        return _stop ? "still open when the test ended" : "still open 20 s after our FIN";
    }

    bool writeAll(SSL* ssl, const QByteArray& data) {
        qint64 offset = 0;
        while (offset < data.size()) {
            const int n = int(std::min<qint64>(16 * KiB, data.size() - offset));
            ERR_clear_error();
            const int result = SSL_write(ssl, data.constData() + offset, n);
            if (result > 0) {
                offset += result;
            } else if (!again(ssl, result)) {
                return false;
            }
        }
        return true;
    }

    void serve(int fd) {
        const auto start = std::chrono::steady_clock::now();
        _failSslError = 0;
        _failErr = 0;
        _failSocketError = 0;
        ServerEnd e;
        // Every way out: record how this connection ended, then free it (run() closes the socket right after).
        auto finish = [&](SSL* ssl, const QByteArray& how) {
            e.how = how;
            e.sslError = _failSslError;
            e.err = _failErr;
            e.socketError = _failSocketError;
            e.unreadAtClose = unreadBytes(fd);
            e.ms = msSince(start);
            SSL_free(ssl);
            {
                std::lock_guard<std::mutex> lock(_mutex);
                _end = e;
            }
            ++_served;
        };
        SSL* ssl = SSL_new(_ctx);
        SSL_set_fd(ssl, fd);
        int result = 0;
        for (;;) {
            ERR_clear_error();
            result = SSL_accept(ssl);
            if (result == 1) {
                break;
            }
            if (!again(ssl, result)) {
                finish(ssl, "handshake failed");
                return;
            }
        }
        QByteArray request;
        char buffer[4096];
        while (!request.contains("\r\n\r\n") && request.size() < 64 * KiB) {
            ERR_clear_error();
            result = SSL_read(ssl, buffer, int(sizeof buffer));
            if (result > 0) {
                request.append(buffer, result);
            } else if (!again(ssl, result)) {
                finish(ssl, "request read failed");
                return;
            }
        }
        {
            std::lock_guard<std::mutex> lock(_mutex);
            _lastRequest = request;
        }
        ++_requests;

        const Scenario& s = _scenario;
        const int connection = _connections;   // this one's number, from 1
        const qint64 size = s.body.size();
        qint64 from = 0;
        if (s.honourRange) {
            for (const QByteArray& line : request.split('\n')) {
                const QByteArray l = line.trimmed().toLower();
                if (l.startsWith("range: bytes=") && l.endsWith('-')) {
                    bool ok = false;
                    const qint64 n = l.mid(13, l.size() - 14).toLongLong(&ok);
                    if (ok && n > 0 && n < size) {
                        from = n;
                    }
                }
            }
        }
        e.from = from;
        const bool redirect = from > 0 && s.lie == Scenario::Lie::Redirect;
        QByteArray head;
        if (redirect) {
            head = "HTTP/1.1 302 Found\r\nLocation: https://127.0.0.1/elsewhere\r\nContent-Length: 0\r\n";
        } else if (from > 0) {
            const qint64 length = size - from + (s.lie == Scenario::Lie::LongerLength ? 1 : 0);
            const qint64 start = s.lie == Scenario::Lie::WrongStart ? from - 1 : from;
            const qint64 total = s.lie == Scenario::Lie::WrongTotal ? size + 1 : size;
            head = "HTTP/1.1 206 Partial Content\r\nContent-Length: " + QByteArray::number(length) +
                   "\r\nContent-Range: bytes " + QByteArray::number(start) + "-" + QByteArray::number(size - 1) + "/" +
                   QByteArray::number(total) + "\r\n";
            if (s.lie == Scenario::Lie::Encoding) {
                head += "Content-Encoding: gzip\r\n";
            }
            if (s.lie == Scenario::Lie::Multipart) {
                head += "Content-Type: multipart/byteranges; boundary=x\r\n";
            }
        } else {
            head = "HTTP/1.1 " + s.status + "\r\n";
            if (s.sendLength) {
                head += "Content-Length: " + QByteArray::number(size) + "\r\n";
            }
        }
        const QByteArray etag = connection > 1 && !s.etagAfterFirst.isEmpty() ? s.etagAfterFirst : s.etag;
        if (!etag.isEmpty()) {
            head += "ETag: " + etag + "\r\n";
        }
        for (const QByteArray& line : s.headers) {
            head += line + "\r\n";
        }
        head += "Connection: close\r\n\r\n";
        const bool headGood = writeAll(ssl, head);
        bool good = headGood;

        const char* const data = s.body.constData() + from;
        const bool drops = s.dropAfter >= 0 && (s.dropConnections == 0 || connection <= s.dropConnections);
        const qint64 rest = redirect ? 0 : size - from;
        const qint64 end = drops ? std::min<qint64>(s.dropAfter, rest) : rest;
        e.of = end;
        qint64 offset = 0;
        int pending = 0;   // a write that must be repeated with the same length
        bool stoppedHolding = false;
        while (good && offset < end) {
            if (pending == 0 && s.holdAfter >= 0 && offset >= s.holdAfter && !_released) {
                if (_stop) {
                    stoppedHolding = true;
                    break;
                }
                sleepMs(2);
                continue;
            }
            int n = pending;
            if (n == 0) {
                qint64 limit = end;
                if (s.holdAfter >= 0 && !_released) {
                    limit = std::min<qint64>(limit, s.holdAfter);
                }
                n = int(std::min<qint64>(16 * KiB, limit - offset));
            }
            ERR_clear_error();
            result = SSL_write(ssl, data + offset, n);
            if (result > 0) {
                offset += result;
                _sent += result;
                pending = 0;
            } else if (again(ssl, result)) {
                pending = n;
            } else {
                good = false;
            }
        }
        e.sent = offset;
        QByteArray how = "sent all";
        if (!headGood) {
            how = "head write failed";
        } else if (!good) {
            how = _stop ? "stopped while writing" : "body write failed";
        } else if (stoppedHolding) {
            how = "stopped while holding";
        } else if (drops) {
            how = "dropped by the scenario";
        }
        if (good && !drops) {
            if (s.close == Scenario::Close::KeepOpen) {
                e.clientEnd = waitForClientClose(ssl);
            } else {
                ERR_clear_error();
                e.shutdownResult = SSL_shutdown(ssl);   // one try: our close_notify (the client may be gone)
                if (s.close == Scenario::Close::HalfClose) {
                    e.clientEnd = halfCloseAndWait(fd);
                }
            }
        }
        finish(ssl, how);
    }

    Scenario _scenario;
    SSL_CTX* _ctx { nullptr };
    int _listen { -1 };
    int _port { 0 };
    std::thread _thread;
    std::atomic<bool> _stop { false };
    std::atomic<bool> _released { false };
    std::atomic<qint64> _sent { 0 };
    std::atomic<int> _requests { 0 };
    std::atomic<int> _connections { 0 };
    std::atomic<int> _served { 0 };
    int _failSslError { 0 };          // the server thread's own: the last call again() gave up on
    unsigned long _failErr { 0 };
    int _failSocketError { 0 };
    mutable std::mutex _mutex;
    QByteArray _lastRequest;
    ServerEnd _end;
};

// ---- jobs ----

std::unique_ptr<QTemporaryDir> g_dir;

QString folder() {
    return g_dir->path();
}

QStringList filesInFolder() {
    return QDir(folder()).entryList(QDir::Files | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
}

TestEndpoint endpointOf(const TlsServer& server) {
    TestEndpoint e;
    e.host = QStringLiteral("127.0.0.1");
    e.port = server.port();
    e.caPem = g_caPem;
    e.now = NOW;
    return e;
}

CheckRequest checkRequest(const TlsServer& server) {
    CheckRequest r;
    r.runningVersion = RUNNING;
    r.publicKey = rawPublicKey(g_feedKey);
    r.packId = QStringLiteral("Darkride");
    r.channel = QStringLiteral("stable");
    r.byHand = true;
    r.test = endpointOf(server);
    return r;
}

DownloadRequest downloadRequest(const TlsServer& server, const QByteArray& signedContent, bool byHand) {
    DownloadRequest r;
    r.runningVersion = RUNNING;
    r.version = QStringLiteral("1.1.5.4");
    r.file.name = NUPKG;
    r.file.size = signedContent.size();
    r.file.sha256 = sha256(signedContent);
    r.folder = folder();
    r.byHand = byHand;
    r.test = endpointOf(server);
    return r;
}

// One job and what came back from it, on this (the main) thread.
struct Run {
    std::unique_ptr<Job> job { std::make_unique<Job>() };
    bool done { false };
    Outcome outcome;
    QList<qint64> progressMs;
    QElapsedTimer clock;

    Run() {
        job->onFinished = [this](const Outcome& o) {
            outcome = o;
            done = true;
        };
        job->onProgress = [this](qint64) { progressMs << clock.elapsed(); };
        clock.start();
    }
    bool wait(int ms) {
        return QTest::qWaitFor([this] { return done; }, ms);
    }
    QByteArray describe() const {
        static const char* const NAMES[] = { "None", "Offline", "Server", "NoSpace", "Refused" };
        return QByteArray(NAMES[int(outcome.failure)]) + " (" + outcome.why.toUtf8() + "), " +
               QByteArray::number(outcome.bytes) + " bytes, " + QByteArray::number(outcome.resumes) + " resume(s)";
    }
};

QMap<QByteArray, QByteArray> headersOf(const QByteArray& request, QByteArray* requestLine) {
    QMap<QByteArray, QByteArray> headers;
    const QList<QByteArray> lines = request.left(request.indexOf("\r\n\r\n")).split('\n');
    for (int i = 0; i < lines.size(); ++i) {
        const QByteArray line = lines[i].trimmed();
        if (i == 0) {
            *requestLine = line;
            continue;
        }
        const int colon = line.indexOf(':');
        headers.insert(line.left(colon).trimmed().toLower(), line.mid(colon + 1).trimmed());
    }
    return headers;
}

} // namespace

void UpdaterFetchTests::initTestCase() {
#ifndef _WIN32
    std::signal(SIGPIPE, SIG_IGN);   // the test server writes to sockets the client may have closed
#endif
    QVERIFY2(QSslSocket::supportsSsl(), "this Qt has no TLS backend");
    qInfo() << "TLS backend:" << QSslSocket::activeBackend() << QSslSocket::sslLibraryVersionString();
    g_feedKey = makeEd25519();
    g_otherFeedKey = makeEd25519();
    QVERIFY(g_feedKey && g_otherFeedKey);
    g_ca = makeCert("Updater fetch test CA", nullptr, nullptr);
    QVERIFY(g_ca.cert);
    g_server = makeCert("127.0.0.1", &g_ca, "IP:127.0.0.1");
    g_otherCa = makeCert("Untrusted test CA", nullptr, nullptr);
    QVERIFY(g_otherCa.cert);
    g_untrusted = makeCert("127.0.0.1", &g_otherCa, "IP:127.0.0.1");
    g_wrongHost = makeCert("other.invalid", &g_ca, "DNS:other.invalid");
    QVERIFY(g_server.cert && g_untrusted.cert && g_wrongHost.cert);
    g_caPem = pemOf(g_ca.cert);
    QVERIFY(g_caPem.startsWith("-----BEGIN CERTIFICATE-----"));
}

void UpdaterFetchTests::cleanupTestCase() {
    for (Cert* c : { &g_ca, &g_server, &g_otherCa, &g_untrusted, &g_wrongHost }) {
        freeCert(*c);
    }
    EVP_PKEY_free(g_feedKey);
    EVP_PKEY_free(g_otherFeedKey);
}

void UpdaterFetchTests::init() {
    g_dir = std::make_unique<QTemporaryDir>();
    QVERIFY(g_dir->isValid());
}

void UpdaterFetchTests::cleanup() {
    g_dir.reset();
}

// ---- rules with no network ----

void UpdaterFetchTests::testUrlRules() {
    const QString host = QStringLiteral("updates.darkride.ai");
    QCOMPARE(QString::fromLatin1(HOST), host);
    QCOMPARE(feedUrl(host, -1, false).toString(), QStringLiteral("https://updates.darkride.ai/win/stable/feed.json"));
    QCOMPARE(feedUrl(host, -1, true).toString(), QStringLiteral("https://updates.darkride.ai/test/win/stable/feed.json"));
    QCOMPARE(packageUrl(host, -1, false, "1.1.5.4", NUPKG).toString(),
             QStringLiteral("https://updates.darkride.ai/packages/1.1.5.4/win/Darkride-1.1.504-full.nupkg"));
    QCOMPARE(packageUrl(host, -1, true, "1.1.5.4", "releases.win.json").toString(),
             QStringLiteral("https://updates.darkride.ai/test/packages/1.1.5.4/win/releases.win.json"));
    QVERIFY(urlAllowed(feedUrl(host, -1, false), host, -1));
    QVERIFY(urlAllowed(feedUrl(host, -1, true), host, -1));
    QVERIFY(urlAllowed(packageUrl(host, -1, false, "1.1.5.4", NUPKG), host, -1));
    QVERIFY(urlAllowed(QUrl("https://127.0.0.1:5000/win/stable/feed.json"), "127.0.0.1", 5000));
    QVERIFY(!urlAllowed(QUrl("https://127.0.0.1:5001/win/stable/feed.json"), "127.0.0.1", 5000));

    const char* const refused[] = {
        "",
        "http://updates.darkride.ai/win/stable/feed.json",
        "https://updates.darkride.ai.example.com/win/stable/feed.json",
        "https://example.com/win/stable/feed.json",
        "https://updates.darkride.ai:443/win/stable/feed.json",
        "https://updates.darkride.ai:8443/win/stable/feed.json",
        "https://user@updates.darkride.ai/win/stable/feed.json",
        "https://user:pw@updates.darkride.ai/win/stable/feed.json",
        "https://updates.darkride.ai/win/stable/feed.json?x=1",
        "https://updates.darkride.ai/win/stable/feed.json#x",
        "https://updates.darkride.ai/packages/../win/stable/feed.json",
        "https://updates.darkride.ai/packages/./win/x",
        "https://updates.darkride.ai/packages/%2e%2e/win/x",
        "https://updates.darkride.ai/packages/%2E/win/x",
        "https://updates.darkride.ai/packages//win/x",
        "https://updates.darkride.ai/packages/win/",
        "https://updates.darkride.ai/packages/a%2fb/win/x",
        "https://updates.darkride.ai/packages/a%5Cb/win/x",
        "https://updates.darkride.ai",
    };
    for (const char* text : refused) {
        QVERIFY2(!urlAllowed(QUrl(QString::fromLatin1(text)), host, -1), text);
    }
}

void UpdaterFetchTests::testPlainFileNames() {
    for (const char* good : { "Darkride-1.1.504-full.nupkg", "releases.win.json", "a", "A_b-c.d" }) {
        QVERIFY2(plainFileName(QString::fromLatin1(good)), good);
    }
    const QString tooLong(129, QLatin1Char('a'));
    QVERIFY(plainFileName(tooLong.left(128)));
    QVERIFY(!plainFileName(tooLong));
    for (const char* bad : { "", ".", "..", ".hidden", "a/b", "a\\b", "C:x", "x.", "a..b", "a b", "CON", "con",
                             "NUL.txt", "COM1.json", "lpt9", "AUX.nupkg", "-", "a\tb" }) {
        QVERIFY2(!plainFileName(QString::fromLatin1(bad)), bad);
    }
    QVERIFY(!plainFileName(QString::fromUtf8("\xc3\xa4.json")));   // a non-ASCII letter
}

void UpdaterFetchTests::testNetworkErrorKinds() {
    QCOMPARE(failureForNetworkError(QNetworkReply::NoError), Failure::None);
    for (const auto e : { QNetworkReply::HostNotFoundError, QNetworkReply::TemporaryNetworkFailureError,
                          QNetworkReply::NetworkSessionFailedError }) {
        QVERIFY2(failureForNetworkError(e) == Failure::Offline, QByteArray::number(int(e)).constData());
    }
    for (const auto e : { QNetworkReply::ConnectionRefusedError, QNetworkReply::RemoteHostClosedError,
                          QNetworkReply::TimeoutError, QNetworkReply::OperationCanceledError,
                          QNetworkReply::SslHandshakeFailedError, QNetworkReply::UnknownNetworkError,
                          QNetworkReply::ContentNotFoundError, QNetworkReply::AuthenticationRequiredError,
                          QNetworkReply::ProxyAuthenticationRequiredError, QNetworkReply::InternalServerError }) {
        QVERIFY2(failureForNetworkError(e) == Failure::Server, QByteArray::number(int(e)).constData());
    }
}

void UpdaterFetchTests::testFileMatches() {
    const QByteArray data = content(100 * KiB + 7, 9);
    const QString path = QDir(folder()).filePath("staged.bin");
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QCOMPARE(f.write(data), qint64(data.size()));
    }
    QVERIFY(fileMatches(path, data.size(), sha256(data)));
    QVERIFY(!fileMatches(path, data.size() - 1, sha256(data)));
    QVERIFY(!fileMatches(path, data.size(), sha256(data.left(10))));
    QVERIFY(!fileMatches(path, data.size(), QByteArray(16, 'x')));
    QVERIFY(!fileMatches(QDir(folder()).filePath("missing.bin"), data.size(), sha256(data)));
#ifdef Q_OS_WIN
    const QString link = QDir(folder()).filePath("link.lnk");
#else
    const QString link = QDir(folder()).filePath("link.bin");
#endif
    QVERIFY(QFile::link(path, link));
    QVERIFY(!fileMatches(link, data.size(), sha256(data)));   // a link is never a staged file
    // security M5: a staged file changed after Ready fails the re-check
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadWrite));
        QVERIFY(f.seek(50 * KiB));
        QCOMPARE(f.write(QByteArray(1, char(data[int(50 * KiB)] ^ 0x5A))), qint64(1));
    }
    QVERIFY(!fileMatches(path, data.size(), sha256(data)));
}

// ---- checks ----

void UpdaterFetchTests::testGoodFeedAndTheRequestBytes() {
    Scenario s;
    s.body = feedSignedBy(g_feedKey);
    s.headers << "Set-Cookie: probe=1; Path=/";
    TlsServer server(g_server, s);
    QVERIFY(server.listening());
    Run run;
    run.job->startCheck(checkRequest(server));
    QVERIFY(run.wait(20000));
    QVERIFY2(run.outcome.failure == Failure::None, run.describe().constData());
    QCOMPARE(run.outcome.feed.verdict, UpdaterFeed::Verdict::Update);
    QCOMPARE(run.outcome.feed.version, QStringLiteral("1.1.5.4"));
    QCOMPARE(run.outcome.feed.files.size(), 2);
    QCOMPARE(run.outcome.bytes, qint64(s.body.size()));
    QCOMPARE(server.requests(), 1);
    QVERIFY(run.progressMs.isEmpty());   // checks send no progress

    // docs' Q10: what a check sends, exactly (the port is the test server's)
    const QByteArray request = server.lastRequest();
    QByteArray requestLine;
    const QMap<QByteArray, QByteArray> headers = headersOf(request, &requestLine);
    QCOMPARE(requestLine, QByteArray("GET /win/stable/feed.json HTTP/1.1"));
    QCOMPARE(headers.value("user-agent"), QByteArray("Darkride/1.1.5.3"));
    QCOMPARE(headers.value("accept-encoding"), QByteArray("identity"));
    QCOMPARE(headers.value("accept-language"), QByteArray("*"));
    QCOMPARE(headers.value("host"), "127.0.0.1:" + QByteArray::number(server.port()));
    const QList<QByteArray> allowed{ "host", "user-agent", "accept-encoding", "accept-language", "connection" };
    for (const QByteArray& name : headers.keys()) {
        QVERIFY2(allowed.contains(name), ("a header this check doesn't send on purpose: " + name).constData());
    }
    QByteArray shown = request;
    shown.replace(":" + QByteArray::number(server.port()) + "\r\n", ":<port>\r\n");
    qInfo().noquote() << "REQUEST BYTES (the port shown as <port>), sha256"
                      << QCryptographicHash::hash(shown, QCryptographicHash::Sha256).toHex() << "\n"
                      << QString::fromLatin1(QByteArray(shown).replace("\r\n", "\\r\\n\n"));

    // a second check keeps no cookie from the first
    TlsServer second(g_server, s);
    QVERIFY(second.listening());
    Run again;
    again.job->startCheck(checkRequest(second));
    QVERIFY(again.wait(20000));
    QVERIFY2(again.outcome.failure == Failure::None, again.describe().constData());
    QVERIFY(!second.lastRequest().toLower().contains("\ncookie:"));
}

void UpdaterFetchTests::testFeedVerdictPassesThrough() {
    Scenario s;
    s.body = feedSignedBy(g_otherFeedKey);
    TlsServer server(g_server, s);
    QVERIFY(server.listening());
    Run run;
    run.job->startCheck(checkRequest(server));
    QVERIFY(run.wait(20000));
    QVERIFY2(run.outcome.failure == Failure::None, run.describe().constData());   // the network part was fine
    QCOMPARE(run.outcome.feed.verdict, UpdaterFeed::Verdict::Refused);
    QCOMPARE(run.outcome.feed.why, QStringLiteral("signature"));
}

void UpdaterFetchTests::testFeedOverCapByLength() {
    Scenario s;
    s.body = QByteArray(300000, '{');
    TlsServer server(g_server, s);
    QVERIFY(server.listening());
    Run run;
    run.job->startCheck(checkRequest(server));
    QVERIFY(run.wait(20000));
    QVERIFY2(run.outcome.failure == Failure::Refused, run.describe().constData());
    QCOMPARE(run.outcome.why, QStringLiteral("feed over 256 KB (its length)"));
    QCOMPARE(run.outcome.bytes, qint64(0));   // refused at the headers
}

void UpdaterFetchTests::testFeedOverCapCounted() {
    Scenario s;
    s.body = QByteArray(300000, '{');
    s.sendLength = false;
    TlsServer server(g_server, s);
    QVERIFY(server.listening());
    Run run;
    run.job->startCheck(checkRequest(server));
    QVERIFY(run.wait(20000));
    QVERIFY2(run.outcome.failure == Failure::Refused, run.describe().constData());
    QCOMPARE(run.outcome.why, QStringLiteral("feed over 256 KB"));
    QVERIFY(run.outcome.bytes <= UpdaterFeed::MAX_FEED_BYTES + TAKE_CHUNK);
}

void UpdaterFetchTests::testRedirectIsRefused() {
    for (const char* status : { "301 Moved Permanently", "302 Found", "303 See Other", "307 Temporary Redirect",
                                "308 Permanent Redirect" }) {
        Scenario s;
        s.status = status;
        s.headers << "Location: https://updates.darkride.ai/elsewhere/feed.json";
        TlsServer server(g_server, s);
        QVERIFY(server.listening());
        Run run;
        run.job->startCheck(checkRequest(server));
        QVERIFY2(run.wait(20000), status);
        QVERIFY2(run.outcome.failure == Failure::Refused, (status + QByteArray(": ") + run.describe()).constData());
        QVERIFY2(run.outcome.why.startsWith(QStringLiteral("redirect")), status);
        QTest::qWait(300);
        QCOMPARE(server.requests(), 1);   // never followed
    }
}

void UpdaterFetchTests::testStatusesAreServerFailures() {
    const QList<QPair<QByteArray, QByteArray>> rows{
        { "404 Not Found", {} },
        { "500 Internal Server Error", {} },
        { "401 Unauthorized", "WWW-Authenticate: Basic realm=\"x\"" },
        { "407 Proxy Authentication Required", "Proxy-Authenticate: Basic realm=\"x\"" },
    };
    for (const auto& row : rows) {
        Scenario s;
        s.status = row.first;
        if (!row.second.isEmpty()) {
            s.headers << row.second;
        }
        TlsServer server(g_server, s);
        QVERIFY(server.listening());
        Run run;
        run.job->startCheck(checkRequest(server));
        QVERIFY2(run.wait(20000), row.first.constData());
        QVERIFY2(run.outcome.failure == Failure::Server, (row.first + ": " + run.describe()).constData());
        QTest::qWait(300);
        QVERIFY2(server.requests() == 1, (row.first + ": nothing is answered or retried").constData());
    }
}

void UpdaterFetchTests::testContentEncodingIsRefused() {
    {
        Scenario s;
        s.body = feedSignedBy(g_feedKey);
        s.headers << "Content-Encoding: gzip";
        TlsServer server(g_server, s);
        QVERIFY(server.listening());
        Run run;
        run.job->startCheck(checkRequest(server));
        QVERIFY(run.wait(20000));
        QVERIFY2(run.outcome.failure == Failure::Refused, run.describe().constData());
        QCOMPARE(run.outcome.why, QStringLiteral("content-encoding"));
    }
    {
        Scenario s;   // identity is the one encoding taken
        s.body = feedSignedBy(g_feedKey);
        s.headers << "Content-Encoding: identity";
        TlsServer server(g_server, s);
        QVERIFY(server.listening());
        Run run;
        run.job->startCheck(checkRequest(server));
        QVERIFY(run.wait(20000));
        QVERIFY2(run.outcome.failure == Failure::None, run.describe().constData());
        QCOMPARE(run.outcome.feed.verdict, UpdaterFeed::Verdict::Update);
    }
}

void UpdaterFetchTests::testUntrustedCertificateFails() {
    Scenario s;
    s.body = feedSignedBy(g_feedKey);
    TlsServer server(g_untrusted, s);
    QVERIFY(server.listening());
    Run run;
    run.job->startCheck(checkRequest(server));
    QVERIFY(run.wait(20000));
    QVERIFY2(run.outcome.failure == Failure::Server, run.describe().constData());
    QCOMPARE(run.outcome.bytes, qint64(0));
    QCOMPARE(server.requests(), 0);   // nothing was sent over it
}

void UpdaterFetchTests::testWrongHostCertificateFails() {
    Scenario s;
    s.body = feedSignedBy(g_feedKey);
    TlsServer server(g_wrongHost, s);
    QVERIFY(server.listening());
    Run run;
    run.job->startCheck(checkRequest(server));
    QVERIFY(run.wait(20000));
    QVERIFY2(run.outcome.failure == Failure::Server, run.describe().constData());
    QCOMPARE(run.outcome.bytes, qint64(0));
    QCOMPARE(server.requests(), 0);
}

// ---- downloads ----

namespace {

// The capped (automatic) download, with the server ending the connection as `close` says. The server's own record of
// how it ended is printed whatever the outcome (a capped download on Windows lost its last 0.5 MiB when the
// server closed; this names the side).
void cappedDownload(Scenario::Close close) {
    const QByteArray data = content(4 * MiB, 1);
    Scenario s;
    s.body = data;
    s.close = close;
    s.honourRange = true;   // as our updates host: a close before every byte was handed over is resumed
    s.etag = "\"capped-1\"";
    TlsServer server(g_server, s);
    QVERIFY(server.listening());
    Run run;
    run.job->startDownload(downloadRequest(server, data, false));
    QVERIFY(run.wait(30000));
    // KeepOpen/HalfClose: the server waits for the client's close before it records its end
    const bool served = QTest::qWaitFor([&server] { return server.served() > 0; }, 25000);
    const QByteArray serverEnd = served ? server.end().describe() : QByteArray("still serving after 25 s");
    qInfo() << "server end:" << serverEnd.constData();
    qInfo() << "client end:" << run.describe().constData() << "after" << run.outcome.runningMs << "ms";
    QVERIFY2(run.outcome.failure == Failure::None, (run.describe() + "; server end: " + serverEnd).constData());
    // performance P1: a server that closes after its last byte on every connection (Now) costs at most 2 resumes
    QVERIFY2(run.outcome.resumes <= 2, run.describe().constData());
    QCOMPARE(run.outcome.bytes, qint64(data.size()));
    const double rate = double(run.outcome.bytes) * 1000.0 / double(std::max<qint64>(run.outcome.runningMs, 1));
    qInfo() << "automatic download:" << run.outcome.bytes << "bytes in" << run.outcome.runningMs << "ms ="
            << rate / double(AUTOMATIC_BYTES_PER_SECOND) << "of 1 MB/s; progress at" << run.progressMs;
    QVERIFY(rate >= 0.9 * AUTOMATIC_BYTES_PER_SECOND);
    QVERIFY(rate <= 1.1 * AUTOMATIC_BYTES_PER_SECOND);
    QVERIFY(fileMatches(QDir(folder()).filePath(NUPKG), data.size(), sha256(data)));
    QCOMPARE(filesInFolder(), QStringList{ NUPKG });   // no .part left
    QVERIFY(run.progressMs.size() >= 2);
    for (int i = 1; i < run.progressMs.size(); ++i) {
        QVERIFY2(run.progressMs[i] - run.progressMs[i - 1] >= 900, "progress at most once a second");
    }
}

} // namespace

void UpdaterFetchTests::testAutomaticDownloadIsCappedAndVerified() {
    cappedDownload(Scenario::Close::Now);
}

void UpdaterFetchTests::testAutomaticDownloadServerKeepsOpen() {
    cappedDownload(Scenario::Close::KeepOpen);
}

void UpdaterFetchTests::testAutomaticDownloadServerHalfCloses() {
    cappedDownload(Scenario::Close::HalfClose);
}

void UpdaterFetchTests::testByHandDownloadIsNotCapped() {
    const QByteArray data = content(8 * MiB, 2);
    Scenario s;
    s.body = data;
    TlsServer server(g_server, s);
    QVERIFY(server.listening());
    Run run;
    run.job->startDownload(downloadRequest(server, data, true));
    QVERIFY(run.wait(30000));
    QVERIFY2(run.outcome.failure == Failure::None, run.describe().constData());
    const double rate = double(run.outcome.bytes) * 1000.0 / double(std::max<qint64>(run.outcome.runningMs, 1));
    qInfo() << "by-hand download:" << run.outcome.bytes << "bytes in" << run.outcome.runningMs << "ms";
    QVERIFY(rate > 2.0 * AUTOMATIC_BYTES_PER_SECOND);
    QVERIFY(fileMatches(QDir(folder()).filePath(NUPKG), data.size(), sha256(data)));
}

void UpdaterFetchTests::testNotEnoughFreeSpace() {
    const QByteArray data = content(64 * KiB, 3);
    Scenario s;
    s.body = data;
    {
        TlsServer server(g_server, s);
        QVERIFY(server.listening());
        DownloadRequest request = downloadRequest(server, data, true);
        request.test.freeSpace = [&](const QString&) { return qint64(data.size()) + FREE_SPACE_MARGIN - 1; };
        Run run;
        run.job->startDownload(request);
        QVERIFY(run.wait(20000));
        QVERIFY2(run.outcome.failure == Failure::NoSpace, run.describe().constData());
        QCOMPARE(run.outcome.why, QStringLiteral("not enough free space"));
        QTest::qWait(200);
        QCOMPARE(server.connections(), 0);   // checked before any network
        QVERIFY(filesInFolder().isEmpty());
    }
    {
        TlsServer server(g_server, s);   // exactly enough
        QVERIFY(server.listening());
        DownloadRequest request = downloadRequest(server, data, true);
        request.test.freeSpace = [&](const QString&) { return qint64(data.size()) + FREE_SPACE_MARGIN; };
        Run run;
        run.job->startDownload(request);
        QVERIFY(run.wait(20000));
        QVERIFY2(run.outcome.failure == Failure::None, run.describe().constData());
    }
}

void UpdaterFetchTests::testLeftoversAreReplaced() {
    const QByteArray data = content(64 * KiB, 4);
    for (const QString& name : QStringList{ NUPKG, NUPKG + QStringLiteral(".part") }) {
        QFile f(QDir(folder()).filePath(name));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("an earlier run's leftover");
    }
    Scenario s;
    s.body = data;
    TlsServer server(g_server, s);
    QVERIFY(server.listening());
    Run run;
    run.job->startDownload(downloadRequest(server, data, true));
    QVERIFY(run.wait(20000));
    QVERIFY2(run.outcome.failure == Failure::None, run.describe().constData());
    QVERIFY(fileMatches(QDir(folder()).filePath(NUPKG), data.size(), sha256(data)));
    QCOMPARE(filesInFolder(), QStringList{ NUPKG });
}

void UpdaterFetchTests::testLengthOverSignedSizeIsRefused() {
    const QByteArray data = content(64 * KiB, 5);
    Scenario s;
    s.body = data + "x";
    TlsServer server(g_server, s);
    QVERIFY(server.listening());
    Run run;
    run.job->startDownload(downloadRequest(server, data, true));
    QVERIFY(run.wait(20000));
    QVERIFY2(run.outcome.failure == Failure::Refused, run.describe().constData());
    QCOMPARE(run.outcome.why, QStringLiteral("length over the signed size"));
    QCOMPARE(run.outcome.bytes, qint64(0));
    QVERIFY(filesInFolder().isEmpty());
}

void UpdaterFetchTests::testLengthUnderSignedSizeIsRefused() {
    const QByteArray data = content(64 * KiB, 6);
    Scenario s;
    s.body = data.left(data.size() - 10);
    TlsServer server(g_server, s);
    QVERIFY(server.listening());
    Run run;
    run.job->startDownload(downloadRequest(server, data, true));
    QVERIFY(run.wait(20000));
    QVERIFY2(run.outcome.failure == Failure::Refused, run.describe().constData());
    QCOMPARE(run.outcome.why, QStringLiteral("length under the signed size"));
    QVERIFY(filesInFolder().isEmpty());
}

void UpdaterFetchTests::testBytePastSignedSizeIsRefused() {
    const QByteArray data = content(256 * KiB, 7);
    Scenario s;
    s.body = data + "x";
    s.sendLength = false;
    TlsServer server(g_server, s);
    QVERIFY(server.listening());
    Run run;
    run.job->startDownload(downloadRequest(server, data, true));
    QVERIFY(run.wait(20000));
    QVERIFY2(run.outcome.failure == Failure::Refused, run.describe().constData());
    QCOMPARE(run.outcome.why, QStringLiteral("a byte past the signed size"));
    QVERIFY(filesInFolder().isEmpty());
}

void UpdaterFetchTests::testShortFileIsRefused() {
    const QByteArray data = content(256 * KiB, 8);
    Scenario s;
    s.body = data.left(data.size() - 10);
    s.sendLength = false;
    TlsServer server(g_server, s);
    QVERIFY(server.listening());
    Run run;
    run.job->startDownload(downloadRequest(server, data, true));
    QVERIFY(run.wait(20000));
    QVERIFY2(run.outcome.failure == Failure::Refused, run.describe().constData());
    QCOMPARE(run.outcome.why, QStringLiteral("short file"));
    QVERIFY(filesInFolder().isEmpty());
}

void UpdaterFetchTests::testWrongHashIsRefused() {
    const QByteArray data = content(256 * KiB, 9);
    Scenario s;
    s.body = content(256 * KiB, 10);   // the same size, other bytes
    TlsServer server(g_server, s);
    QVERIFY(server.listening());
    Run run;
    run.job->startDownload(downloadRequest(server, data, true));
    QVERIFY(run.wait(20000));
    QVERIFY2(run.outcome.failure == Failure::Refused, run.describe().constData());
    QCOMPARE(run.outcome.why, QStringLiteral("sha256"));
    QVERIFY(filesInFolder().isEmpty());
}

void UpdaterFetchTests::testDroppedDownloadFails() {
    const QByteArray data = content(1 * MiB, 11);
    Scenario s;
    s.body = data;
    s.dropAfter = 512 * KiB;
    TlsServer server(g_server, s);
    QVERIFY(server.listening());
    Run run;
    run.job->startDownload(downloadRequest(server, data, true));
    QVERIFY(run.wait(20000));
    QVERIFY2(run.outcome.failure == Failure::Server, run.describe().constData());
    QVERIFY2(run.outcome.why.contains(QStringLiteral("thrown away")), run.describe().constData());   // N4
    QVERIFY(filesInFolder().isEmpty());
}

// ---- resumes ----

namespace {

// The Range start the client asked for in `request` (-1: none).
qint64 rangeStart(const QByteArray& request) {
    const QByteArray lower = request.toLower();
    const QByteArray key = "\nrange: bytes=";
    const qsizetype at = lower.indexOf(key);
    if (at < 0) {
        return -1;
    }
    const qsizetype dash = lower.indexOf('-', at + key.size());
    return dash < 0 ? -1 : lower.mid(at + key.size(), dash - at - key.size()).toLongLong();
}

// The server closes once after 3.5 MiB of 4 (no TLS goodbye), then answers the Range request with a good 206.
void resumeAfterClose(bool byHand) {
    const QByteArray data = content(4 * MiB, 21);
    const qint64 dropAt = 3 * MiB + 512 * KiB;
    Scenario s;
    s.body = data;
    s.dropAfter = dropAt;
    s.dropConnections = 1;
    s.honourRange = true;
    s.etag = "\"resume-1\"";
    TlsServer server(g_server, s);
    QVERIFY(server.listening());
    Run run;
    run.job->startDownload(downloadRequest(server, data, byHand));
    QVERIFY(run.wait(30000));
    const bool served = QTest::qWaitFor([&server] { return server.served() >= 2; }, 10000);
    const QByteArray serverEnd = served ? server.end().describe() : QByteArray("the resume not served");
    const qint64 from = rangeStart(server.lastRequest());
    qInfo() << "client end:" << run.describe().constData() << "after" << run.outcome.runningMs << "ms";
    qInfo() << "server end (the resume):" << serverEnd.constData();
    qInfo() << "resumed from" << from << "with" << dropAt << "sent before the close";
    QVERIFY2(run.outcome.failure == Failure::None, (run.describe() + "; server end: " + serverEnd).constData());
    QCOMPARE(run.outcome.resumes, 1);
    QCOMPARE(server.requests(), 2);
    QVERIFY(fileMatches(QDir(folder()).filePath(NUPKG), data.size(), sha256(data)));
    QCOMPARE(filesInFolder(), QStringList{ NUPKG });
    QVERIFY(server.lastRequest().toLower().contains("\nif-range: \"resume-1\""));
    QVERIFY(from > 0 && from <= dropAt);
    // What the reply held at the close was taken first: every byte sent before it (Secure Transport and OpenSSL hand
    // them all over; Windows' schannel can lose what it still held, which is what the resume is for).
    if (QSslSocket::activeBackend() != QStringLiteral("schannel")) {
        QCOMPARE(from, dropAt);
    }
}

// One download whose server closes once after 256 KiB of 1 MiB, then answers the resume as `s` says; it must fail
// as `failure` with `why` in its reason, after exactly 2 requests, leaving no file.
void resumeMustFail(Scenario s, Failure failure, const QString& why, const QByteArray& label) {
    const QByteArray data = content(1 * MiB, 23);
    s.body = data;
    s.dropAfter = 256 * KiB;
    s.dropConnections = 1;
    TlsServer server(g_server, s);
    QVERIFY2(server.listening(), label.constData());
    Run run;
    run.job->startDownload(downloadRequest(server, data, true));
    QVERIFY2(run.wait(20000), label.constData());
    const QByteArray d = label + ": " + run.describe();
    qInfo() << d.constData();
    QVERIFY2(run.outcome.failure == failure, d.constData());
    QVERIFY2(run.outcome.why.contains(why), d.constData());
    QVERIFY2(run.outcome.resumes == 1, d.constData());
    QVERIFY2(server.requests() == 2, d.constData());
    QVERIFY2(rangeStart(server.lastRequest()) > 0, d.constData());
    QVERIFY2(filesInFolder().isEmpty(), d.constData());
}

} // namespace

void UpdaterFetchTests::testResumeAfterCloseCapped() {
    resumeAfterClose(false);
}

void UpdaterFetchTests::testResumeAfterCloseByHand() {
    resumeAfterClose(true);
}

void UpdaterFetchTests::testResumeRefusedWith200EndsSafely() {
    Scenario s;   // honourRange off: the Range request gets the whole file again (200), never taken
    resumeMustFail(s, Failure::Server, QStringLiteral("would not resume"), "200 to Range");
    if (QTest::currentTestFailed()) {
        return;
    }
    resumeMustFail(s, Failure::Server, QStringLiteral("thrown away"), "200 to Range (N4)");
}

void UpdaterFetchTests::testResumeLiesAreRefused() {
    const QList<QPair<QByteArray, Scenario::Lie>> lies{
        { "wrong start", Scenario::Lie::WrongStart },   { "wrong total", Scenario::Lie::WrongTotal },
        { "longer length", Scenario::Lie::LongerLength }, { "gzip", Scenario::Lie::Encoding },
        { "multipart", Scenario::Lie::Multipart },      { "redirect", Scenario::Lie::Redirect },
    };
    for (const auto& lie : lies) {
        Scenario s;
        s.honourRange = true;
        s.lie = lie.second;
        resumeMustFail(s, Failure::Refused, QString(), lie.first);
        if (QTest::currentTestFailed()) {
            return;
        }
    }
}

void UpdaterFetchTests::testResumeChangedFileFails() {
    Scenario s;
    s.honourRange = true;
    s.etag = "\"v1\"";
    s.etagAfterFirst = "\"v2\"";   // the same bytes, but the host says it is another file: never joined
    resumeMustFail(s, Failure::Server, QStringLiteral("changed between connections"), "another ETag");
}

void UpdaterFetchTests::testFourthCloseFails() {
    const QByteArray data = content(2 * MiB, 25);
    Scenario s;
    s.body = data;
    s.dropAfter = 256 * KiB;   // every connection closes after 256 KiB of its own
    s.honourRange = true;
    TlsServer server(g_server, s);
    QVERIFY(server.listening());
    Run run;
    run.job->startDownload(downloadRequest(server, data, true));
    QVERIFY(run.wait(30000));
    QVERIFY2(run.outcome.failure == Failure::Server, run.describe().constData());
    QVERIFY2(run.outcome.why.contains(QStringLiteral("after 3 resume(s)")), run.describe().constData());
    QCOMPARE(run.outcome.resumes, MAX_RESUMES);
    QCOMPARE(server.requests(), MAX_RESUMES + 1);
    QVERIFY(filesInFolder().isEmpty());
}

void UpdaterFetchTests::testCheckNeverResumes() {
    Scenario s;
    s.body = QByteArray(64 * KiB, 'x');   // a feed-sized answer, closed part way
    s.dropAfter = 16 * KiB;
    s.dropConnections = 1;
    s.honourRange = true;                 // the server would resume; the check must not ask
    TlsServer server(g_server, s);
    QVERIFY(server.listening());
    Run run;
    run.job->startCheck(checkRequest(server));
    QVERIFY(run.wait(20000));
    QVERIFY2(run.outcome.failure == Failure::Server, run.describe().constData());
    QCOMPARE(run.outcome.resumes, 0);
    QTest::qWait(500);   // a resume would come at once
    QCOMPARE(server.requests(), 1);
    QCOMPARE(rangeStart(server.lastRequest()), qint64(-1));
}

void UpdaterFetchTests::testDeletedJobLeavesNoFile() {
    const QByteArray data = content(2 * MiB, 12);
    Scenario s;
    s.body = data;
    s.holdAfter = 256 * KiB;
    TlsServer server(g_server, s);
    QVERIFY(server.listening());
    auto run = std::make_unique<Run>();
    run->job->startDownload(downloadRequest(server, data, true));
    QVERIFY(QTest::qWaitFor([&] { return run->job->bytesTaken() >= 256 * KiB; }, 20000));
    QVERIFY(QFile::exists(QDir(folder()).filePath(NUPKG + ".part")));
    run.reset();   // the Job goes: its thread ends and the half-written file is deleted
    QVERIFY(filesInFolder().isEmpty());
}

void UpdaterFetchTests::testNoProgressTimesOut() {
    const QByteArray data = content(1 * MiB, 13);
    Scenario s;
    s.body = data;
    s.holdAfter = 64 * KiB;   // and never released
    TlsServer server(g_server, s);
    QVERIFY(server.listening());
    Run run;
    run.job->startDownload(downloadRequest(server, data, true));
    QVERIFY(run.wait(45000));
    QVERIFY2(run.outcome.failure == Failure::Server, run.describe().constData());
    QCOMPARE(run.outcome.why, QStringLiteral("no byte for 30 s"));
    QVERIFY(run.outcome.runningMs >= 28000);
    QVERIFY(filesInFolder().isEmpty());
}

void UpdaterFetchTests::testAutomaticPauseResumesWithoutBurst() {
    const QByteArray data = content(6 * MiB, 14);
    Scenario s;
    s.body = data;
    // As cappedDownload: a capped download can lose the reply's last bytes when the server closes (seen on Windows),
    // and our updates host answers the resume's Range request, so this server does too.
    s.honourRange = true;
    s.etag = "\"pause-1\"";
    TlsServer server(g_server, s);
    QVERIFY(server.listening());
    Run run;
    QElapsedTimer wall;
    wall.start();
    run.job->startDownload(downloadRequest(server, data, false));
    QVERIFY(QTest::qWaitFor([&] { return run.job->bytesTaken() >= 1 * MiB; }, 10000));
    run.job->setPaused(true);
    QTest::qWait(300);   // the next tick sees the flag
    const qint64 atPause = run.job->bytesTaken();
    QTest::qWait(5000);
    QCOMPARE(run.job->bytesTaken(), atPause);   // nothing taken while paused
    QVERIFY(!run.done);
    const qint64 buffered = run.job->bytesBufferedAtLastLook();
    qInfo() << "automatic, 5 s paused: taken" << atPause << "server sent" << server.bodySent() << "reply held" << buffered;
    QVERIFY(buffered <= AUTOMATIC_READ_BUFFER + 256 * KiB);

    QElapsedTimer resumed;
    run.job->setPaused(false);
    resumed.start();
    QVERIFY(QTest::qWaitFor([&] { return run.job->bytesTaken() > atPause; }, 1000));
    const qint64 flowMs = resumed.elapsed();
    QVERIFY(QTest::qWaitFor([&] { return resumed.elapsed() >= 400; }, 1000));
    const qint64 takenIn = run.job->bytesTaken() - atPause;
    const qint64 elapsed = resumed.elapsed();
    qInfo() << "after the resume: first bytes in" << flowMs << "ms;" << takenIn << "bytes in" << elapsed << "ms";
    QVERIFY2(flowMs <= 250, "bytes flow again within about one tick");
    QVERIFY2(takenIn <= elapsed * AUTOMATIC_BYTES_PER_SECOND / 1000 + 3 * AUTOMATIC_TICK_BYTES, "no burst after a pause");

    QVERIFY(run.wait(30000));
    qInfo() << "client end:" << run.describe().constData() << "after" << run.outcome.runningMs << "ms";
    QVERIFY2(run.outcome.failure == Failure::None, run.describe().constData());
    QVERIFY2(run.outcome.resumes <= 2, run.describe().constData());   // performance P1, as cappedDownload
    QVERIFY(fileMatches(QDir(folder()).filePath(NUPKG), data.size(), sha256(data)));
    QVERIFY(run.outcome.runningMs <= wall.elapsed() - 4500);   // paused time isn't running time
}

void UpdaterFetchTests::testByHandPauseHoldsSixtySeconds() {
    const QByteArray data = content(64 * MiB, 15);
    Scenario s;
    s.body = data;
    s.holdAfter = 1 * MiB;
    TlsServer server(g_server, s);
    QVERIFY(server.listening());
    Run run;
    QElapsedTimer wall;
    wall.start();
    run.job->startDownload(downloadRequest(server, data, true));
    QVERIFY(QTest::qWaitFor([&] { return run.job->bytesTaken() >= 1 * MiB; }, 20000));
    QCOMPARE(run.job->bytesTaken(), 1 * MiB);
    run.job->setPaused(true);
    server.release();   // the server now sends all it can

    QTest::qWait(5000);
    const qint64 sentAt5 = server.bodySent();
    QCOMPARE(run.job->bytesTaken(), 1 * MiB);
    QTest::qWait(55000);
    const qint64 sentAt60 = server.bodySent();
    const qint64 buffered = run.job->bytesBufferedAtLastLook();
    qInfo() << "by hand, 60 s paused: server sent" << sentAt5 << "bytes by 5 s and" << sentAt60
            << "by 60 s; the reply held" << buffered << "; taken" << run.job->bytesTaken();
    QCOMPARE(run.job->bytesTaken(), 1 * MiB);    // nothing taken while paused (physics N-b)
    QVERIFY(!run.done);                            // no timeout while paused (security S1)
    QVERIFY2(sentAt60 - sentAt5 <= 512 * KiB, "the server is held by TCP, not still sending");
    QVERIFY2(sentAt60 <= 1 * MiB + 24 * MiB, "bounded: the reply's buffer and the two kernels' buffers");
    QVERIFY2(buffered <= BY_HAND_READ_BUFFER + 256 * KiB, "the reply holds about one buffer");

    QElapsedTimer resumed;
    run.job->setPaused(false);
    resumed.start();
    QVERIFY(QTest::qWaitFor([&] { return run.job->bytesTaken() > 1 * MiB; }, 1000));
    QVERIFY2(resumed.elapsed() <= 250, "the resume wakes the job within about one tick");
    QVERIFY(run.wait(60000));
    QVERIFY2(run.outcome.failure == Failure::None, run.describe().constData());
    QVERIFY(fileMatches(QDir(folder()).filePath(NUPKG), data.size(), sha256(data)));
    QVERIFY(run.outcome.runningMs <= wall.elapsed() - 55000);
}
