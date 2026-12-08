//
//  UpdaterFeedTests.cpp
//  tests/updater-common/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "UpdaterFeedTests.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtTest/QtTest>

#include <openssl/evp.h>

#include "updater/UpdaterFeed.h"

QTEST_GUILESS_MAIN(UpdaterFeedTests)

using namespace UpdaterFeed;

namespace {
// A key made for this run only (never saved), and a second one for the wrong-key row.
EVP_PKEY* g_key = nullptr;
EVP_PKEY* g_otherKey = nullptr;

EVP_PKEY* makeKey() {
    EVP_PKEY* key = nullptr;
    EVP_PKEY_CTX* ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, nullptr);
    if (ctx && EVP_PKEY_keygen_init(ctx) == 1) {
        EVP_PKEY_keygen(ctx, &key);
    }
    EVP_PKEY_CTX_free(ctx);
    return key;
}

QByteArray publicKey(EVP_PKEY* key) {
    QByteArray raw(32, '\0');
    size_t length = 32;
    EVP_PKEY_get_raw_public_key(key, reinterpret_cast<unsigned char*>(raw.data()), &length);
    return raw;
}

QByteArray sign(EVP_PKEY* key, const QByteArray& message) {
    QByteArray signature(64, '\0');
    size_t length = 64;
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    EVP_DigestSignInit(ctx, nullptr, nullptr, nullptr, key);
    EVP_DigestSign(ctx, reinterpret_cast<unsigned char*>(signature.data()), &length,
                   reinterpret_cast<const unsigned char*>(message.constData()), size_t(message.size()));
    EVP_MD_CTX_free(ctx);
    return signature;
}

const QString RUNNING = QStringLiteral("1.1.5.3");
const QDateTime NOW = QDateTime::fromString(QStringLiteral("2026-12-10T12:00:00Z"), Qt::ISODate);
const QString HASH_A = QString(64, QLatin1Char('a'));
const QString HASH_B = QString(64, QLatin1Char('b'));

// The payload of a good feed for 1.1.5.4 on the stable channel; rows change one thing.
QJsonObject goodPayload() {
    QJsonObject nupkg{ { "name", "Darkride-1.1.504-full.nupkg" }, { "size", 212345678.0 }, { "sha256", HASH_A } };
    QJsonObject releases{ { "name", "releases.win.json" }, { "size", 812.0 }, { "sha256", HASH_B } };
    return QJsonObject{
        { "format", 1 },
        { "channel", "stable" },
        { "platform", "win-x64" },
        { "published", "2026-12-06T12:00:00Z" },
        { "expires", "2027-03-06T12:00:00Z" },
        { "stop", false },
        { "version", "1.1.5.4" },
        { "package", "1.1.504" },
        { "notes", "https://github.com/caitlynmeeks/darkride-interface/releases/tag/v1.1.5.4" },
        { "files", QJsonArray{ releases, nupkg } },   // out of order on purpose: the nupkg comes back first
    };
}

QByteArray envelope(const QByteArray& payloadBytes, EVP_PKEY* key) {
    const QJsonObject e{ { "format", 1 },
                         { "payload", QString::fromLatin1(payloadBytes.toBase64()) },
                         { "signature", QString::fromLatin1(sign(key, payloadBytes).toBase64()) } };
    return QJsonDocument(e).toJson(QJsonDocument::Compact);
}

QByteArray feedOf(const QJsonObject& payload, EVP_PKEY* key = nullptr) {
    return envelope(QJsonDocument(payload).toJson(QJsonDocument::Compact), key ? key : g_key);
}

Result readAt(const QByteArray& feed, const QDateTime& newestSeen = QDateTime(), const QString& channel = "stable",
              const QDateTime& now = NOW, const QString& packId = "Darkride") {
    return readFeed(feed, publicKey(g_key), packId, channel, newestSeen, now, RUNNING);
}

QJsonObject with(QJsonObject p, const char* key, const QJsonValue& value) {
    p.insert(QLatin1String(key), value);
    return p;
}
} // namespace

void UpdaterFeedTests::initTestCase() {
    g_key = makeKey();
    g_otherKey = makeKey();
    QVERIFY(g_key && g_otherKey);
    QVERIFY(publicKey(g_key) != publicKey(g_otherKey));
}

void UpdaterFeedTests::cleanupTestCase() {
    EVP_PKEY_free(g_key);
    EVP_PKEY_free(g_otherKey);
}

void UpdaterFeedTests::testGoodFeedIsAnUpdate() {
    const Result r = readAt(feedOf(goodPayload()));
    QCOMPARE(r.why, QStringLiteral("update"));
    QCOMPARE(r.verdict, Verdict::Update);
    QCOMPARE(r.version, QStringLiteral("1.1.5.4"));
    QCOMPARE(r.package, QStringLiteral("1.1.504"));
    QCOMPARE(r.published, QDateTime::fromString(QStringLiteral("2026-12-06T12:00:00Z"), Qt::ISODate));
    QCOMPARE(r.expires, QDateTime::fromString(QStringLiteral("2027-03-06T12:00:00Z"), Qt::ISODate));   // code read 1, item 1
    QCOMPARE(r.files.size(), 2);
    QCOMPARE(r.files[0].name, QStringLiteral("Darkride-1.1.504-full.nupkg"));
    QCOMPARE(r.files[0].size, qint64(212345678));
    QCOMPARE(r.files[0].sha256, QByteArray::fromHex(HASH_A.toLatin1()));
    QCOMPARE(r.files[1].name, QStringLiteral("releases.win.json"));
    QVERIFY(!r.notesUrl.isEmpty());
}

void UpdaterFeedTests::testAByteChangedIsRefused() {
    const QByteArray payload = QJsonDocument(goodPayload()).toJson(QJsonDocument::Compact);
    QByteArray changed = payload;
    changed.replace("1.1.5.4", "1.1.5.9");   // the signature was made over the original bytes
    const QJsonObject e{ { "format", 1 },
                         { "payload", QString::fromLatin1(changed.toBase64()) },
                         { "signature", QString::fromLatin1(sign(g_key, payload).toBase64()) } };
    const Result r = readAt(QJsonDocument(e).toJson());
    QCOMPARE(r.verdict, Verdict::Refused);
    QCOMPARE(r.why, QStringLiteral("signature"));
    QVERIFY(!r.published.isValid());   // nothing from an unsigned feed is kept
}

void UpdaterFeedTests::testWrongKeyIsRefused() {
    const Result r = readAt(feedOf(goodPayload(), g_otherKey));
    QCOMPARE(r.verdict, Verdict::Refused);
    QCOMPARE(r.why, QStringLiteral("signature"));
}

void UpdaterFeedTests::testAllZeroKeyIsRefused() {
    const QByteArray payload = QJsonDocument(goodPayload()).toJson(QJsonDocument::Compact);
    QVERIFY(!verifyEd25519(QByteArray(32, '\0'), payload, sign(g_key, payload)));
    QVERIFY(!verifyEd25519(QByteArray(32, '\0'), payload, QByteArray(64, '\0')));
    QVERIFY(verifyEd25519(publicKey(g_key), payload, sign(g_key, payload)));   // the control
    const Result r = readFeed(feedOf(goodPayload()), QByteArray(32, '\0'), "Darkride", "stable", QDateTime(), NOW,
                              RUNNING);
    QCOMPARE(r.verdict, Verdict::Refused);
}

void UpdaterFeedTests::testEnvelopeShapesAreRefused() {
    const QByteArray good = feedOf(goodPayload());
    QJsonObject e = QJsonDocument::fromJson(good).object();
    const QList<QByteArray> bad = {
        QByteArray("not json"),
        QByteArray("[]"),
        QJsonDocument(with(e, "format", 2)).toJson(),
        QJsonDocument(with(e, "extra", 1)).toJson(),
        QJsonDocument(with(e, "payload", "not base64 !!")).toJson(),
        QJsonDocument(with(e, "signature", QString::fromLatin1(QByteArray(63, 'x').toBase64()))).toJson(),
    };
    for (const QByteArray& feed : bad) {
        const Result r = readAt(feed);
        QCOMPARE(r.verdict, Verdict::Refused);
        QVERIFY(!r.published.isValid());
    }
    QCOMPARE(readAt(good).verdict, Verdict::Update);   // the control
}

void UpdaterFeedTests::testOverSizeFeedIsRefused() {
    QJsonObject p = with(goodPayload(), "notes", QString(MAX_FEED_BYTES, QLatin1Char('x')));
    const Result r = readAt(feedOf(p));
    QCOMPARE(r.verdict, Verdict::Refused);
    QCOMPARE(r.why, QStringLiteral("feed over 256 KB"));
}

void UpdaterFeedTests::testOtherChannelIsRefused() {
    QCOMPARE(readAt(feedOf(goodPayload()), QDateTime(), "test").why, QStringLiteral("feed for another channel"));
    QCOMPARE(readAt(feedOf(with(goodPayload(), "channel", "test")), QDateTime(), "test").verdict, Verdict::Update);
}

void UpdaterFeedTests::testOtherPlatformIsRefused() {
    QCOMPARE(readAt(feedOf(with(goodPayload(), "platform", "mac-arm64"))).why, QStringLiteral("feed for another platform"));
}

void UpdaterFeedTests::testOlderThanSeenIsRefusedEqualIsNot() {
    const QDateTime seen = QDateTime::fromString(QStringLiteral("2026-12-07T00:00:00Z"), Qt::ISODate);
    const Result older = readAt(feedOf(goodPayload()), seen);
    QCOMPARE(older.verdict, Verdict::Refused);
    QCOMPARE(older.why, QStringLiteral("older than a feed seen before"));
    const QDateTime same = QDateTime::fromString(QStringLiteral("2026-12-06T12:00:00Z"), Qt::ISODate);
    QCOMPARE(readAt(feedOf(goodPayload()), same).verdict, Verdict::Update);
    QCOMPARE(readAt(feedOf(with(goodPayload(), "published", "2026-12-06T12:00:00+01:00"))).why,
             QStringLiteral("published or expires"));   // UTC with a Z only
}

void UpdaterFeedTests::testExpiredIsQuietAndKeepsTheTime() {
    const QDateTime later = QDateTime::fromString(QStringLiteral("2027-03-07T00:00:00Z"), Qt::ISODate);
    const Result r = readAt(feedOf(goodPayload()), QDateTime(), "stable", later);
    QCOMPARE(r.verdict, Verdict::Expired);
    QVERIFY(r.published.isValid());
}

// security M2: a stop entry raises the floor, so the older pre-stop feed can't be replayed afterwards
void UpdaterFeedTests::testStopEntryIsQuietAndKeepsTheTime() {
    QJsonObject stop{ { "format", 1 }, { "channel", "stable" }, { "platform", "win-x64" },
                      { "published", "2026-12-08T09:00:00Z" }, { "expires", "2027-03-08T09:00:00Z" }, { "stop", true } };
    const Result r = readAt(feedOf(stop));
    QCOMPARE(r.verdict, Verdict::Stopped);
    QVERIFY(r.published.isValid());
    const Result replay = readAt(feedOf(goodPayload()), r.published);
    QCOMPARE(replay.verdict, Verdict::Refused);
    QCOMPARE(replay.why, QStringLiteral("older than a feed seen before"));
    QCOMPARE(readAt(feedOf(with(goodPayload(), "stop", "no"))).verdict, Verdict::Refused);
}

// security M1: equal is the normal case and lower is our own rollback: both up to date, never refused
void UpdaterFeedTests::testEqualAndLowerVersionsAreUpToDate() {
    QJsonObject equal = with(with(goodPayload(), "version", "1.1.5.3"), "package", "1.1.503");
    QCOMPARE(readAt(feedOf(equal)).verdict, Verdict::UpToDate);
    QJsonObject lower = with(with(goodPayload(), "version", "1.1.5.2"), "package", "1.1.502");
    const Result r = readAt(feedOf(lower));
    QCOMPARE(r.verdict, Verdict::UpToDate);
    QVERIFY(r.published.isValid());
}

void UpdaterFeedTests::testPackageMismatchIsRefused() {
    QCOMPARE(readAt(feedOf(with(goodPayload(), "package", "1.1.505"))).why, QStringLiteral("version or package number"));
    QCOMPARE(readAt(feedOf(with(goodPayload(), "version", "1.1.5.4-beta"))).verdict, Verdict::Refused);
}

void UpdaterFeedTests::testFileRulesAreRefused() {
    const QJsonArray good = goodPayload().value("files").toArray();
    const QJsonObject nupkg = good[1].toObject();
    const QJsonObject releases = good[0].toObject();
    const QList<QJsonArray> bad = {
        QJsonArray{ nupkg },                                                        // one file
        QJsonArray{ nupkg, releases, with(releases, "name", "readme.txt") },       // a third
        QJsonArray{ nupkg, nupkg },                                                 // a name twice
        QJsonArray{ with(nupkg, "name", "darkride-1.1.504-full.nupkg"), releases }, // off by case
        QJsonArray{ with(nupkg, "name", "Darkride-1.1.504-full.nupkg."), releases },// a trailing dot
        QJsonArray{ with(nupkg, "name", "..\\Darkride-1.1.504-full.nupkg"), releases },
        QJsonArray{ with(nupkg, "name", "Darkride-1.1.505-full.nupkg"), releases }, // another package's
        QJsonArray{ with(nupkg, "size", 0.0), releases },
        QJsonArray{ with(nupkg, "size", 1.5), releases },
        QJsonArray{ with(nupkg, "size", 2147483648.0), with(releases, "size", 1.0) }, // over 2 GB together
        QJsonArray{ with(nupkg, "sha256", HASH_A.toUpper()), releases },
        QJsonArray{ with(nupkg, "sha256", HASH_A.left(63)), releases },
        QJsonArray{ with(nupkg, "extra", 1), releases },
    };
    for (const QJsonArray& files : bad) {
        const Result r = readAt(feedOf(with(goodPayload(), "files", files)));
        QVERIFY2(r.verdict == Verdict::Refused, qPrintable(QJsonDocument(files).toJson(QJsonDocument::Compact)));
        QVERIFY(r.published.isValid());   // ours, so the time is kept (M2)
    }
}

// The build's package id names the package (Darkride, or DarkrideLab in a lab build): each build takes only its own
// package, and an id that isn't 1-32 ASCII letters and digits refuses every feed before it is read.
void UpdaterFeedTests::testPackageIdNamesThePackage() {
    QJsonObject lab = goodPayload();
    QJsonArray files = lab.value("files").toArray();
    files[1] = with(files[1].toObject(), "name", "DarkrideLab-1.1.504-full.nupkg");
    lab.insert("files", files);
    Result r = readAt(feedOf(lab), QDateTime(), "stable", NOW, "DarkrideLab");
    QCOMPARE(r.why, QStringLiteral("update"));
    QCOMPARE(r.verdict, Verdict::Update);
    QCOMPARE(r.files[0].name, QStringLiteral("DarkrideLab-1.1.504-full.nupkg"));
    // a lab build never takes a real install's package, and a real build never takes a lab one
    r = readAt(feedOf(goodPayload()), QDateTime(), "stable", NOW, "DarkrideLab");
    QCOMPARE(r.verdict, Verdict::Refused);
    QCOMPARE(r.why, QStringLiteral("files: name, size or sha256"));
    r = readAt(feedOf(lab), QDateTime(), "stable", NOW, "Darkride");
    QCOMPARE(r.verdict, Verdict::Refused);
    QCOMPARE(r.why, QStringLiteral("files: name, size or sha256"));
    // not 1-32 ASCII letters and digits: refused before the feed is read
    const QStringList bad{ QString(), QStringLiteral("Darkride Lab"), QStringLiteral("Dark-ride"),
                           QStringLiteral("..\\Darkride"), QStringLiteral("Darkride/"), QStringLiteral("Darkride\n"),
                           QString(33, QLatin1Char('a')), QStringLiteral("Darkrid\u00e9") };
    for (const QString& id : bad) {
        QVERIFY2(!packIdOk(id), qPrintable(id));
        r = readAt(feedOf(goodPayload()), QDateTime(), "stable", NOW, id);
        QCOMPARE(r.verdict, Verdict::Refused);
        QCOMPARE(r.why, QStringLiteral("package id"));
        QVERIFY(!r.published.isValid());
    }
    QVERIFY(packIdOk(QString(32, QLatin1Char('a'))));   // the longest
    QVERIFY(packIdOk(QStringLiteral("Darkride")));
    QVERIFY(packIdOk(QStringLiteral("DarkrideLab")));
}

void UpdaterFeedTests::testNotesLinkIsFiltered() {
    const Result r = readAt(feedOf(with(goodPayload(), "notes", "https://example.com/notes")));
    QCOMPARE(r.verdict, Verdict::Update);   // a link we drop isn't a refusal
    QVERIFY(r.notesUrl.isEmpty());
}
