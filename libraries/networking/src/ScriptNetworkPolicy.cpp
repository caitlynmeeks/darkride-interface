//
//  ScriptNetworkPolicy.cpp
//
//  Created by scripting on 2026-10-30.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "ScriptNetworkPolicy.h"

#include <cstring>

#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFileInfo>
#include <QtCore/QMutex>
#include <QtCore/QRegularExpression>
#include <QtCore/QSet>
#include <QtCore/QStringList>
#include <QtNetwork/QHostInfo>
#include <QtNetwork/QNetworkInterface>

#include <DependencyManager.h>
#include <PathUtils.h>
#include <ScriptCaller.h>
#include <SettingHandle.h>
#include <SettingManager.h>

#include "NetworkLogging.h"
#include "NodeList.h"

#if defined(Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK(6, 4, 0)
#include <windows.h>
#endif

namespace {

const QStringList WEB_SCHEMES { "http", "https", "ws", "wss" };
const QString ASSET_SCHEME = "atp";
const QString WORLD_LEFT = "the world the script belongs to was left";

bool inIPv4Block(quint32 address, quint32 block, int bits) {
    const quint32 mask = bits == 0 ? 0 : (0xffffffffu << (32 - bits));
    return (address & mask) == block;
}

bool isPrivateIPv4(quint32 address) {
    return inIPv4Block(address, 0x00000000u, 8)      // 0.0.0.0/8: this network
        || inIPv4Block(address, 0x0A000000u, 8)      // 10/8
        || inIPv4Block(address, 0x64400000u, 10)     // 100.64/10: carrier-grade NAT, shared address space
        || inIPv4Block(address, 0x7F000000u, 8)      // 127/8: loopback
        || inIPv4Block(address, 0xA9FE0000u, 16)     // 169.254/16: link-local (and the cloud metadata address)
        || inIPv4Block(address, 0xAC100000u, 12)     // 172.16/12
        || inIPv4Block(address, 0xC0000000u, 24)     // 192.0.0/24: protocol assignments
        || inIPv4Block(address, 0xC0A80000u, 16)     // 192.168/16
        || inIPv4Block(address, 0xC6120000u, 15)     // 198.18/15: benchmarking
        || inIPv4Block(address, 0xE0000000u, 4)      // 224/4: multicast
        || inIPv4Block(address, 0xF0000000u, 4);     // 240/4: reserved, and the broadcast address
}

// An IPv4 address carried in IPv6 (::ffff:a.b.c.d) as the IPv4 address; an IPv6 address without its scope.
QHostAddress plainAddress(const QHostAddress& address) {
    bool isIPv4 = false;
    const quint32 ipv4 = address.toIPv4Address(&isIPv4);
    if (isIPv4) {
        return QHostAddress(ipv4);
    }
    QHostAddress plain(address);
    plain.setScopeId(QString());
    return plain;
}

// The address of one computer on a private network, the kind the LAN world allow list holds (a plain address).
bool isLanComputerAddress(const QHostAddress& plain) {
    if (plain.protocol() == QAbstractSocket::IPv4Protocol) {
        const quint32 ipv4 = plain.toIPv4Address();
        return inIPv4Block(ipv4, 0x0A000000u, 8)        // 10/8
            || inIPv4Block(ipv4, 0xAC100000u, 12)       // 172.16/12
            || inIPv4Block(ipv4, 0xC0A80000u, 16)       // 192.168/16
            || inIPv4Block(ipv4, 0x64400000u, 10);      // 100.64/10: shared address space (carrier-grade NAT, VPNs)
    }
    return plain.protocol() == QAbstractSocket::IPv6Protocol && (plain.isUniqueLocalUnicast() || plain.isSiteLocal());
}

// Whether this is an address of one of this computer's own network ports (a plain address). The ports' addresses are
// asked of the system at most once a second and kept as plain addresses in between: a judgement in a world on a
// trusted computer (a script may ask many a frame) pays a lock, a clock read and a few compares. An address this
// computer got less than a second ago may be missed for that long, and one it lost may count as its own for that long.
bool isOwnAddress(const QHostAddress& plain) {
    static constexpr qint64 MAX_AGE_MS = 1000;
    static QMutex mutex;
    static QElapsedTimer age;
    static QList<QHostAddress> own;
    QMutexLocker locker(&mutex);
    if (!age.isValid() || age.elapsed() > MAX_AGE_MS) {
        own.clear();
        for (const QHostAddress& address : QNetworkInterface::allAddresses()) {
            own.append(plainAddress(address));
        }
        age.start();
    }
    return own.contains(plain);
}

// Where the world the client is in runs: its place, and its address when it is a computer of the person's network
// that isn't on the allow list.
struct WorldPlace {
    ScriptNetworkPolicy::Place place { ScriptNetworkPolicy::Place::Remote };
    QHostAddress untrustedLan;
};

// Judged from the copy the domain handler keeps of its connection (DomainHandler::currentConnection: what the
// connection was made to), never from the handler's address now; while no world is known, nothing is local.
WorldPlace placeOfWorld(const DomainHandler::Connection& connection) {
    WorldPlace place;
    if (ScriptNetworkPolicy::isStrict()) {
        return place;   // every world counts as remote; nothing loosens it
    }
    if (connection.id == 0) {
        return place;   // before a server answers, an address in a link is only what the link says
    }
    QHostAddress address;
    if (connection.serverless) {
        // a world loaded from a file here has no host; one from a web address is judged by the address in the link (a
        // name other than localhost is no address of this computer and none the person chose)
        const QString host = connection.url.host().toLower();
        if (host.isEmpty() || host == "localhost") {
            place.place = ScriptNetworkPolicy::Place::ThisComputer;
            return place;
        }
        address = QHostAddress(host);
    } else {
        address = connection.address;
    }
    if (address.isNull()) {
        return place;
    }
    const QHostAddress plain = plainAddress(address);
    if (plain.isLoopback()) {
        place.place = ScriptNetworkPolicy::Place::ThisComputer;
        return place;
    }
    if (!isLanComputerAddress(plain)) {
        return place;   // no other address is ever on the list, which isn't read
    }
    place.place = ScriptNetworkPolicy::placeOfWorldAddress(plain, ScriptNetworkPolicy::lanWorldAllowList());
    if (place.place == ScriptNetworkPolicy::Place::Remote) {
        place.untrustedLan = plain;
    }
    return place;
}

WorldPlace placeOfWorld() {
    auto nodeList = DependencyManager::get<NodeList>();
    if (!nodeList) {
        return WorldPlace();
    }
    return placeOfWorld(*nodeList->getDomainHandler().currentConnection());
}

// A line for the log once per text, however often the list is read.
void logOnce(const QString& line) {
    static QMutex mutex;
    static QSet<QString> logged;
    QMutexLocker locker(&mutex);
    if (!logged.contains(line)) {
        logged.insert(line);
        qCWarning(networking).noquote() << line;
    }
}

}  // namespace

const QString ScriptNetworkPolicy::LAN_WORLD_ALLOW_LIST_SETTING = "private/network/lanWorldAllowList";
const char* ScriptNetworkPolicy::LAN_WORLD_ALLOW_LIST_ENV = "DARKRIDE_LAN_WORLD_ALLOW_LIST";

bool ScriptNetworkPolicy::isPrivateAddress(const QHostAddress& address) {
    if (address.isNull()) {
        return true;
    }
    bool isIPv4 = false;
    const quint32 ipv4 = address.toIPv4Address(&isIPv4);   // an IPv4-mapped IPv6 address converts too
    if (isIPv4) {
        return isPrivateIPv4(ipv4);
    }
    if (address.protocol() != QAbstractSocket::IPv6Protocol) {
        return true;
    }
    if (address == QHostAddress(QHostAddress::AnyIPv6) || address.isLoopback() || address.isLinkLocal() ||
        address.isSiteLocal() || address.isUniqueLocalUnicast() || address.isMulticast()) {
        return true;
    }
    // an IPv4 address carried in IPv6 by a translator (64:ff9b::/96) or the deprecated compatible form (::/96)
    const Q_IPV6ADDR bytes = address.toIPv6Address();
    static const quint8 NAT64[12] = { 0x00, 0x64, 0xff, 0x9b, 0, 0, 0, 0, 0, 0, 0, 0 };
    static const quint8 COMPATIBLE[12] = { 0 };
    if (memcmp(bytes.c, NAT64, 12) == 0 || memcmp(bytes.c, COMPATIBLE, 12) == 0) {
        const quint32 carried = (quint32(bytes.c[12]) << 24) | (quint32(bytes.c[13]) << 16) |
                                (quint32(bytes.c[14]) << 8) | quint32(bytes.c[15]);
        return isPrivateIPv4(carried);
    }
    return false;
}

bool ScriptNetworkPolicy::isLocalHostName(const QString& hostName) {
    const QString host = hostName.toLower();
    if (host.isEmpty() || host == "localhost") {
        return true;
    }
    if (!host.contains('.')) {
        return true;    // a name on the local network (printer, nas, router)
    }
    static const QStringList LOCAL_SUFFIXES { ".localhost", ".local", ".lan", ".home", ".internal", ".home.arpa",
                                              ".in-addr.arpa", ".ip6.arpa" };
    for (const QString& suffix : LOCAL_SUFFIXES) {
        if (host.endsWith(suffix)) {
            return true;
        }
    }
    return false;
}

bool ScriptNetworkPolicy::isLocalOrigin(const QUrl& scriptUrl) {
    if (scriptUrl.isEmpty()) {
        return false;   // unknown: held to the rule
    }
    const QString scheme = scriptUrl.scheme().toLower();
    if (scheme == "file" || scheme == "qrc") {
        return true;
    }
    if (!WEB_SCHEMES.contains(scheme)) {
        // atp (the world's asset server) and about (an entities engine itself, an embedded entity script): judged by
        // the world; no scheme at all (a bare path, or an entity script's own code standing in for its URL): not a
        // URL, so not local. The engines give file URLs for scripts from disk.
        return false;
    }
    const QString host = scriptUrl.host().toLower();
    const QHostAddress address(host);
    return address.isNull() ? isLocalHostName(host) : isPrivateAddress(address);
}

ScriptNetworkPolicy::Place ScriptNetworkPolicy::worldPlace() {
    return placeOfWorld().place;
}

bool ScriptNetworkPolicy::isWorldLocal() {
    return worldPlace() == Place::ThisComputer;
}

QString ScriptNetworkPolicy::placeKey(Place place) {
    switch (place) {
        case Place::ThisComputer:
            return "local";
        case Place::TrustedLan:
            return "lan";
        case Place::Remote:
            break;
    }
    return "remote";
}

ScriptNetworkPolicy::World ScriptNetworkPolicy::world() {
    World world;
    auto nodeList = DependencyManager::get<NodeList>();
    if (!nodeList) {
        return world;
    }
    // one copy: the three values belong to one moment
    const auto connection = nodeList->getDomainHandler().currentConnection();
    world.readable = true;
    world.epoch = connection->epoch;
    world.connection = connection->id;
    world.place = placeOfWorld(*connection).place;
    return world;
}

ScriptNetworkPolicy::Place ScriptNetworkPolicy::placeOfWorldAddress(const QHostAddress& address,
                                                                    const QList<QHostAddress>& allowList) {
    if (address.isNull()) {
        return Place::Remote;
    }
    const QHostAddress plain = plainAddress(address);
    if (plain.isLoopback()) {
        return Place::ThisComputer;   // before the list is asked: no entry makes this computer less
    }
    // the kinds of address the list never holds are refused before it is asked, whatever a caller's list says
    if (!isLanComputerAddress(plain) || !allowList.contains(plain) || isOwnAddress(plain)) {
        return Place::Remote;
    }
    return Place::TrustedLan;
}

QList<QHostAddress> ScriptNetworkPolicy::parseLanWorldAllowList(const QStringList& entries, QStringList* refused) {
    static const QRegularExpression SEPARATORS("[,\\s]+");
    static const QRegularExpression DOTTED_IPV4("^[0-9]{1,3}(\\.[0-9]{1,3}){3}$");
    QList<QHostAddress> addresses;
    auto refuse = [refused](const QString& entry, const QString& why) {
        if (refused) {
            refused->append(QString("\"%1\" left out: %2").arg(entry.left(80), why));
        }
    };
    for (const QString& entry : entries) {
        for (const QString& part : entry.split(SEPARATORS, Qt::SkipEmptyParts)) {
            QHostAddress address;
            // an IPv4 address in its four parts only (no "10.1", no octal or hex parts); an IPv6 one as Qt reads it
            const bool readable = part.contains(':') ? address.setAddress(part)
                                                     : DOTTED_IPV4.match(part).hasMatch() && address.setAddress(part);
            if (!readable) {
                refuse(part, "it isn't one computer's address (names, ranges and patterns can't be trusted)");
                continue;
            }
            const QHostAddress plain = plainAddress(address);
            if (plain.isLoopback()) {
                continue;   // this computer: local without the list
            }
            if (plain.isLinkLocal()) {
                refuse(part, "a link-local address changes and belongs to one network port; give the computer's "
                             "ordinary address on your network");
                continue;
            }
            if (!isLanComputerAddress(plain)) {
                refuse(part, "only an address on a private network (a computer of your own network) can be trusted");
                continue;
            }
            if (!addresses.contains(plain)) {
                addresses.append(plain);
            }
        }
    }
    return addresses;
}

QList<QHostAddress> ScriptNetworkPolicy::lanWorldAllowList() {
    static const QList<QHostAddress> fromEnvironment = [] {
        QStringList refused;
        const QList<QHostAddress> list =
            parseLanWorldAllowList({ qEnvironmentVariable(LAN_WORLD_ALLOW_LIST_ENV) }, &refused);
        for (const QString& line : refused) {
            logOnce(QString("%1: %2").arg(LAN_WORLD_ALLOW_LIST_ENV, line));
        }
        if (!list.isEmpty()) {
            QStringList shown;
            for (const QHostAddress& address : list) {
                shown.append(address.toString());
            }
            logOnce(QString("These computers of the network are trusted (%1): %2")
                        .arg(LAN_WORLD_ALLOW_LIST_ENV, shown.join(", ")));
        }
        return list;
    }();
    QList<QHostAddress> list = fromEnvironment;
    if (!DependencyManager::isSet<Setting::Manager>()) {
        return list;
    }
    // the setting is read at every call (a computer taken off the list counts at the next decision), but parsed again
    // only when it changed: a script that reads its settings every frame in a world of the network pays a compare
    static QMutex cacheMutex;
    static bool cached = false;
    static QStringList cachedEntries;
    static QList<QHostAddress> cachedList;   // the environment's and the setting's
    Settings settings;
    const QStringList entries = settings.value(LAN_WORLD_ALLOW_LIST_SETTING).toStringList();   // a list, or one text
    QStringList refused;
    {
        QMutexLocker locker(&cacheMutex);
        if (cached && entries == cachedEntries) {
            return cachedList;
        }
        cached = true;
        cachedEntries = entries;
        for (const QHostAddress& address : parseLanWorldAllowList(entries, &refused)) {
            if (!list.contains(address)) {
                list.append(address);
            }
        }
        cachedList = list;
    }
    for (const QString& line : refused) {
        logOnce(QString("%1: %2").arg(LAN_WORLD_ALLOW_LIST_SETTING, line));
    }
    return list;
}

QHostAddress ScriptNetworkPolicy::untrustedLanWorldAddress() {
    const QHostAddress address = placeOfWorld().untrustedLan;
    // one of this computer's own addresses is never trusted as another computer (placeOfWorldAddress)
    return address.isNull() || isOwnAddress(address) ? QHostAddress() : address;
}

QString ScriptNetworkPolicy::untrustedLanWorldHint() {
    const QHostAddress address = placeOfWorld().untrustedLan;
    if (address.isNull()) {
        return QString();
    }
    const QString shown = address.toString();
    if (isOwnAddress(address)) {
        return QString("This world is reached at this computer's address on your network (%1), so it's treated like a "
                       "world from the internet. To have it count as this computer's own, open it at localhost.")
            .arg(shown);
    }
    return QString("This world runs on another computer on your network (%1), so it's treated like a world from the "
                   "internet. If that computer is yours, you can trust it: start Darkride with the environment "
                   "variable %2=%1. Its scripts can then reach the computers you trust, but never this computer's "
                   "files or services.")
        .arg(shown, LAN_WORLD_ALLOW_LIST_ENV);
}

bool ScriptNetworkPolicy::isStrict() {
    static const bool strict = qEnvironmentVariable("DARKRIDE_SCRIPT_NETWORK_STRICT") == "1";
    return strict;
}

// A file's path with links followed and "." and ".." resolved; a path that names no file is cleaned by its spelling.
static QString canonicalPath(const QString& path) {
    const QString canonical = QFileInfo(path).canonicalFilePath();
    return canonical.isEmpty() ? QDir::cleanPath(path) : canonical;
}

#ifdef Q_OS_WIN
// Whether a part of the path below the folder is a link of any kind. The app's scripts folder holds none on Windows
// (the build and the installer copy it), so a path through one doesn't count as the app's own.
static bool linkBelowFolder(const QString& folder, const QString& path) {
    QString walked = folder;
    const QStringList parts = path.mid(folder.size() + 1).split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const QString& part : parts) {
        walked += QLatin1Char('/');
        walked += part;
#if QT_VERSION >= QT_VERSION_CHECK(6, 4, 0)
        const QFileInfo info(walked);
        if (info.isJunction() || info.isSymLink()) {
            return true;
        }
#else
        // no QFileInfo::isJunction before Qt 6.4: any reparse point counts
        const DWORD attributes = GetFileAttributesW(QDir::toNativeSeparators(walked).toStdWString().c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
            return true;
        }
#endif
    }
    return false;
}
#endif

bool ScriptNetworkPolicy::isAppScript(const QUrl& scriptUrl) {
    if (scriptUrl.scheme().toLower() == "qrc") {
        return true;
    }
    if (!scriptUrl.isLocalFile()) {
        return false;
    }
    const QUrl defaults = PathUtils::defaultScriptsLocation();
    if (!defaults.isLocalFile()) {
        return false;
    }
    // both paths canonical, so that a path which only starts in the folder ("scripts/../..") doesn't count; the app's
    // own paths never hold a backslash (a separator on Windows, a plain character elsewhere)
    const QString local = scriptUrl.toLocalFile();
    if (local.contains('\\')) {
        return false;
    }
    const QString folder = canonicalPath(defaults.toLocalFile());
    const QString path = canonicalPath(local);
    if (folder.isEmpty() || folder == "/") {
        return false;
    }
    if (path.compare(folder, PathUtils::getFSCaseSensitivity()) == 0) {
        return true;
    }
    if (!path.startsWith(folder + "/", PathUtils::getFSCaseSensitivity())) {
        return false;
    }
#ifdef Q_OS_WIN
    if (linkBelowFolder(folder, path)) {
        return false;
    }
#endif
    return true;
}

bool ScriptNetworkPolicy::applies(const QUrl& origin, Place place) {
    if (isStrict()) {
        return !isAppScript(origin);
    }
    // only a world of this computer lifts the rule; a world on a trusted computer of the network is held to it
    return !isLocalOrigin(origin) && place != Place::ThisComputer;
}

bool ScriptNetworkPolicy::isRefusedAddress(const QHostAddress& address, Place place) {
    if (!isPrivateAddress(address)) {
        return false;
    }
    if (place != Place::TrustedLan || isStrict() || address.isNull()) {
        return true;
    }
    // the one thing a trusted computer's world has more: the web addresses of the computers on the list now. The
    // kinds of address the list never holds, and this computer's own, are refused before the list is asked
    const QHostAddress plain = plainAddress(address);
    if (plain.isLoopback() || !isLanComputerAddress(plain) || isOwnAddress(plain)) {
        return true;
    }
    return !lanWorldAllowList().contains(plain);
}

ScriptNetworkPolicy::Decision ScriptNetworkPolicy::check(const QUrl& target, const QUrl& origin, Place place) {
    Decision decision;
    if (ScriptCaller::isRetired()) {
        // a script of a world that was left reaches nothing more, wherever it came from (security #32)
        decision.allowed = false;
        decision.reason = WORLD_LEFT;
        return decision;
    }
    if (!applies(origin, place)) {
        return decision;
    }
    const QString scheme = target.scheme().toLower();
    if (scheme == ASSET_SCHEME) {
        return decision;    // the world's own asset server, reached through the world's connection
    }
    if (!WEB_SCHEMES.contains(scheme)) {
        decision.allowed = false;
        decision.reason = scheme.isEmpty() ? "not a web address" : "not a web address (" + scheme + ")";
        return decision;
    }
    const QString host = target.host().toLower();
    if (host.isEmpty()) {
        decision.allowed = false;
        decision.reason = "no host in the address";
        return decision;
    }
    const QHostAddress address(host);
    if (!address.isNull()) {
        if (isRefusedAddress(address, place)) {
            decision.allowed = false;
            decision.reason = "an address on this machine or its network";
        }
        return decision;
    }
    if (isLocalHostName(host)) {
        decision.allowed = false;
        decision.reason = "a name for this machine or its network";
        return decision;
    }
    decision.allowed = false;
    decision.needsLookup = true;
    return decision;
}

ScriptNetworkPolicy::Decision ScriptNetworkPolicy::checkAddresses(const QList<QHostAddress>& addresses, Place place) {
    Decision decision;
    if (addresses.isEmpty()) {
        decision.allowed = false;
        decision.reason = "the name has no address";
        return decision;
    }
    for (const QHostAddress& address : addresses) {
        if (isRefusedAddress(address, place)) {
            // one private answer among public ones refuses the name: a name that answers both ways is a sign of rebinding
            decision.allowed = false;
            decision.reason = "the name leads to an address on this machine or its network (" + address.toString() + ")";
            return decision;
        }
    }
    // an IPv4 answer first when there is one: a machine without working IPv6 would fail on an IPv6 one, where the
    // network manager used to try the next
    decision.address = addresses.first();
    for (const QHostAddress& address : addresses) {
        if (address.protocol() == QAbstractSocket::IPv4Protocol) {
            decision.address = address;
            break;
        }
    }
    return decision;
}

void ScriptNetworkPolicy::pin(QNetworkRequest& request, const Decision& decision) {
    if (!decision.allowed || decision.address.isNull()) {
        return;
    }
    QUrl url = request.url();
    const QString name = url.host();
    if (name.isEmpty() || !QHostAddress(name).isNull()) {
        return;
    }
    url.setHost(decision.address.toString());   // an IPv6 address gets its brackets from QUrl
    request.setUrl(url);
    qCDebug(networking) << "a script's request to" << name << "pinned to" << decision.address.toString();
    const int port = url.port(-1);
    request.setRawHeader("Host", (port == -1 ? name : name + ":" + QString::number(port)).toUtf8());
    // the name travels in the Host header, which is HTTP/1.1's: HTTP/2 names the server from the URL (now the
    // address) and a host serving many sites refuses it. Qt 5 asks for HTTP/1.1 by default; Qt 6 asks for HTTP/2
    request.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
    const QString scheme = url.scheme().toLower();
    if (scheme == "https" || scheme == "wss") {
        request.setPeerVerifyName(name);
    }
}

void ScriptNetworkPolicy::decide(const QUrl& target, const QUrl& origin, QObject* context,
                                 std::function<void(const Decision&)> callback, Place place) {
    const Decision first = check(target, origin, place);
    if (!first.needsLookup) {
        callback(first);
        return;
    }
    QHostInfo::lookupHost(target.host(), context, [callback, place](const QHostInfo& info) {
        if (ScriptCaller::isRetired()) {
            // the world was left while the name was looked up (the callback runs on the script's own thread)
            Decision decision;
            decision.allowed = false;
            decision.reason = WORLD_LEFT;
            callback(decision);
            return;
        }
        if (info.error() != QHostInfo::NoError) {
            Decision decision;
            decision.allowed = false;
            decision.reason = "the name could not be looked up (" + info.errorString() + ")";
            callback(decision);
            return;
        }
        callback(checkAddresses(info.addresses(), place));
    });
}

bool ScriptNetworkPolicy::decideBlocking(const QUrl& target, const QUrl& origin, QString& reason, Place place) {
    Decision decision = check(target, origin, place);
    if (decision.needsLookup) {
        const QHostInfo info = QHostInfo::fromName(target.host());
        if (info.error() != QHostInfo::NoError) {
            reason = "the name could not be looked up (" + info.errorString() + ")";
            return false;
        }
        decision = checkAddresses(info.addresses(), place);
    }
    reason = decision.reason;
    return decision.allowed;
}

QString ScriptNetworkPolicy::refusalLine(const QUrl& origin, const QUrl& target, const QString& reason) {
    // a line stays a line: a very long address (code in a URL) is cut
    static constexpr int MAX_SHOWN = 200;
    auto shown = [](const QUrl& url) {
        const QString text = url.toDisplayString();
        return text.length() > MAX_SHOWN ? text.left(MAX_SHOWN) + "..." : text;
    };
    QString line = QString("%1 may not reach %2: %3. Scripts loaded over the network reach public web addresses only, "
                           "and in a world on a home-network computer you trust, the computers you trust too. Scripts "
                           "loaded from this computer, and worlds it serves, reach any address.")
                       .arg(origin.isEmpty() ? QString("a script") : shown(origin), shown(target), reason);
    const QString hint = untrustedLanWorldHint();
    if (!hint.isEmpty()) {
        line += " " + hint;
    }
    return line;
}
