//
//  UpdaterFeed.cpp
//  interface/src/updater
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "UpdaterFeed.h"

#ifdef DARKRIDE_UPDATER_FEED // the Windows app and tests/updater-common only (CMake); nothing in other builds

#include <cmath>

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QSet>

#include <openssl/evp.h>

#include "UpdaterCommon.h"

namespace UpdaterFeed {

namespace {

Result refused(const QString& why, const QDateTime& published = QDateTime()) {
    Result r;
    r.verdict = Verdict::Refused;
    r.why = why;
    r.published = published;
    return r;
}

// Strict base64 (no stray characters); false when it isn't.
bool decodeBase64(const QJsonValue& value, QByteArray* out) {
    if (!value.isString()) {
        return false;
    }
    const auto decoded = QByteArray::fromBase64Encoding(value.toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    if (decoded.decodingStatus != QByteArray::Base64DecodingStatus::Ok) {
        return false;
    }
    *out = decoded.decoded;
    return true;
}

// "2026-12-06T12:00:00Z" only: UTC, whole seconds.
QDateTime readTime(const QJsonValue& value) {
    static const QRegularExpression SHAPE(QStringLiteral("^\\d{4}-\\d{2}-\\d{2}T\\d{2}:\\d{2}:\\d{2}Z$"));
    if (!value.isString() || !SHAPE.match(value.toString()).hasMatch()) {
        return QDateTime();
    }
    QDateTime t = QDateTime::fromString(value.toString(), Qt::ISODate);
    return t.isValid() ? t.toUTC() : QDateTime();
}

// A whole number of bytes, 1 to MAX_PACKAGE_BYTES; -1 when it isn't.
qint64 readSize(const QJsonValue& value) {
    if (!value.isDouble()) {
        return -1;
    }
    const double d = value.toDouble();
    if (!(d >= 1.0) || d > double(MAX_PACKAGE_BYTES) || std::floor(d) != d) {
        return -1;
    }
    return qint64(d);
}

// Exactly these keys, no more, no fewer.
bool hasExactly(const QJsonObject& o, std::initializer_list<const char*> keys) {
    if (o.size() != int(keys.size())) {
        return false;
    }
    for (const char* k : keys) {
        if (!o.contains(QLatin1String(k))) {
            return false;
        }
    }
    return true;
}

} // namespace

bool verifyEd25519(const QByteArray& publicKey, const QByteArray& message, const QByteArray& signature) {
    if (publicKey.size() != 32 || signature.size() != 64 || publicKey == QByteArray(32, '\0')) {
        return false;
    }
    EVP_PKEY* key = EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr,
                                                reinterpret_cast<const unsigned char*>(publicKey.constData()), 32);
    if (!key) {
        return false;
    }
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    const bool good = ctx && EVP_DigestVerifyInit(ctx, nullptr, nullptr, nullptr, key) == 1 &&
                      EVP_DigestVerify(ctx, reinterpret_cast<const unsigned char*>(signature.constData()), 64,
                                       reinterpret_cast<const unsigned char*>(message.constData()),
                                       size_t(message.size())) == 1;
    EVP_MD_CTX_free(ctx);
    EVP_PKEY_free(key);
    return good;
}

bool packIdOk(const QString& packId) {
    static const QRegularExpression ID(QRegularExpression::anchoredPattern(QStringLiteral("[A-Za-z0-9]{1,32}")));
    return ID.match(packId).hasMatch();
}

Result readFeed(const QByteArray& feed, const QByteArray& publicKey, const QString& packId, const QString& channel,
                const QDateTime& newestSeen, const QDateTime& now, const QString& runningVersion) {
    // the build's own package id (CMake checked it; a bad one would name no file)
    if (!packIdOk(packId)) {
        return refused(QStringLiteral("package id"));
    }
    // m4: the size first, before any parsing
    if (feed.size() > MAX_FEED_BYTES) {
        return refused(QStringLiteral("feed over 256 KB"));
    }
    // 1. the envelope and the signature over the payload's exact bytes
    QJsonParseError error;
    const QJsonDocument envelopeDoc = QJsonDocument::fromJson(feed, &error);
    if (error.error != QJsonParseError::NoError || !envelopeDoc.isObject()) {
        return refused(QStringLiteral("envelope isn't JSON"));
    }
    const QJsonObject envelope = envelopeDoc.object();
    QByteArray payloadBytes, signature;
    if (!hasExactly(envelope, { "format", "payload", "signature" }) || envelope.value("format") != QJsonValue(1) ||
        !decodeBase64(envelope.value("payload"), &payloadBytes) || !decodeBase64(envelope.value("signature"), &signature)) {
        return refused(QStringLiteral("envelope shape"));
    }
    if (!verifyEd25519(publicKey, payloadBytes, signature)) {
        return refused(QStringLiteral("signature"));
    }

    // 2. the payload: format, channel, platform
    const QJsonDocument payloadDoc = QJsonDocument::fromJson(payloadBytes, &error);
    if (error.error != QJsonParseError::NoError || !payloadDoc.isObject()) {
        return refused(QStringLiteral("payload isn't JSON"));
    }
    const QJsonObject p = payloadDoc.object();
    if (p.value("format") != QJsonValue(1)) {
        return refused(QStringLiteral("payload format"));
    }
    if (!p.value("channel").isString() || p.value("channel").toString() != channel) {
        return refused(QStringLiteral("feed for another channel"));
    }
    if (p.value("platform").toString() != QLatin1String(PLATFORM)) {
        return refused(QStringLiteral("feed for another platform"));
    }
    const QDateTime published = readTime(p.value("published"));
    const QDateTime expires = readTime(p.value("expires"));
    if (!published.isValid() || !expires.isValid() || expires <= published) {
        return refused(QStringLiteral("published or expires"));
    }

    // 3. not older than the newest feed seen on this channel (a replay); from here on the time is stored (M2)
    if (newestSeen.isValid() && published < newestSeen) {
        return refused(QStringLiteral("older than a feed seen before"));
    }
    Result r;
    r.published = published;
    r.expires = expires;

    // 4. expired: quiet
    if (now > expires) {
        r.verdict = Verdict::Expired;
        r.why = QStringLiteral("feed expired");
        return r;
    }
    // 5. a signed stop entry: quiet
    if (!p.value("stop").isBool()) {
        r.why = QStringLiteral("stop isn't true or false");
        return r;   // Refused, with the time kept
    }
    if (p.value("stop").toBool()) {
        r.verdict = Verdict::Stopped;
        r.why = QStringLiteral("stop entry");
        return r;
    }

    // 6. the version and its package number; not higher = quiet (M1)
    if (!hasExactly(p, { "format", "channel", "platform", "published", "expires", "stop", "version", "package", "notes",
                         "files" })) {
        r.why = QStringLiteral("payload keys");
        return r;
    }
    r.version = p.value("version").toString();
    r.package = p.value("package").toString();
    if (!UpdaterCommon::parseVersion(r.version, nullptr) || r.package.isEmpty() ||
        r.package != UpdaterCommon::packageVersion(r.version)) {
        r.why = QStringLiteral("version or package number");
        return r;
    }
    if (!UpdaterCommon::versionLess(runningVersion, r.version)) {
        r.verdict = Verdict::UpToDate;
        r.why = QStringLiteral("version not higher than this one");
        return r;
    }

    // 7. the notes link (empty if it fails; not a refusal)
    if (!p.value("notes").isString()) {
        r.why = QStringLiteral("notes isn't text");
        return r;
    }
    r.notesUrl = UpdaterCommon::filteredNotesUrl(QUrl(p.value("notes").toString(), QUrl::StrictMode));

    // 8. exactly the two files format 1 allows (M3), sizes and hashes
    const QJsonValue filesValue = p.value("files");
    if (!filesValue.isArray() || filesValue.toArray().size() != 2) {
        r.why = QStringLiteral("files: not exactly two");
        return r;
    }
    const QString nupkg = QStringLiteral("%1-%2-full.nupkg").arg(packId, r.package);
    const QString releases = QStringLiteral("releases.win.json");
    static const QRegularExpression SHA256(QStringLiteral("^[0-9a-f]{64}$"));
    QList<File> files;
    qint64 total = 0;
    for (const QJsonValue& v : filesValue.toArray()) {
        const QJsonObject o = v.toObject();
        if (!v.isObject() || !hasExactly(o, { "name", "size", "sha256" }) || !o.value("name").isString() ||
            !o.value("sha256").isString()) {
            r.why = QStringLiteral("files: entry shape");
            return r;
        }
        File f;
        f.name = o.value("name").toString();
        f.size = readSize(o.value("size"));
        const QString hex = o.value("sha256").toString();
        if ((f.name != nupkg && f.name != releases) || f.size < 0 || !SHA256.match(hex).hasMatch()) {
            r.why = QStringLiteral("files: name, size or sha256");
            return r;
        }
        f.sha256 = QByteArray::fromHex(hex.toLatin1());
        total += f.size;
        files.append(f);
    }
    if (files[0].name == files[1].name) {
        r.why = QStringLiteral("files: a name twice");
        return r;
    }
    if (total > MAX_PACKAGE_BYTES) {
        r.why = QStringLiteral("files: over 2 GB");
        return r;
    }
    if (files[0].name != nupkg) {
        files.swapItemsAt(0, 1);
    }
    r.files = files;
    r.verdict = Verdict::Update;
    r.why = QStringLiteral("update");
    return r;
}

} // namespace UpdaterFeed

#endif // DARKRIDE_UPDATER_FEED
