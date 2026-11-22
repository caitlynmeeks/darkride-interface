//
//  ScriptNetworkPolicy.h
//
//  Created by scripting on 2026-10-30.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//
//  The rule for the web requests a script makes itself (XMLHttpRequest, WebSocket) on a person's client: which
//  addresses it may reach, judged by where the script came from.
//
//  A LOCAL script keeps every address, as before: one loaded from this machine (a file, the app's own scripts), one
//  loaded from an address on this machine or its network, or any script of a LOCAL WORLD. A local world is one of THIS
//  COMPUTER: served from it (a loopback address, a sandbox) or loaded from a file here. Any other world is judged as a
//  world from the internet. A script FROM THE NETWORK (such a world) may use the web schemes only (http, https, ws,
//  wss, and atp for the world's own asset server) to public hosts: not the files on this machine, not the services on
//  it or on its network. A host given by name is looked up first and refused when any of its addresses is private.
//
//  A world served from another computer of the person's network that they chose to trust (the LAN world allow list:
//  addresses only, matched to the connected server's address) is a world from the network with ONE thing more: its
//  scripts may also use the web schemes to the computers on that list. Nothing else of a local world is theirs: no
//  file of this machine, no service on it, no other address of the network.
//
//  DARKRIDE_SCRIPT_NETWORK_STRICT=1 holds every script to the rule, local ones too, except the app's own scripts (for
//  testing the refusals on one machine with the client's interface still working). Nothing loosens it.
//

#ifndef hifi_ScriptNetworkPolicy_h
#define hifi_ScriptNetworkPolicy_h

#include <functional>

#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QUrl>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QNetworkRequest>

class ScriptNetworkPolicy {
public:
    /// How a request was judged. When the target is a name, allowed is false and needsLookup true until its
    /// addresses are known (decide() does the lookup).
    struct Decision {
        bool allowed { true };
        bool needsLookup { false };
        QString reason;
        QHostAddress address;   // the name's checked address, the only one a request judged by it may connect to
    };

    /// Where a world runs, from the least to the most its scripts keep: Remote (anywhere else: held to the rule),
    /// TrustedLan (a computer of the person's network on the LAN world allow list: held to the rule, with the listed
    /// computers' web addresses added), ThisComputer (the rule is lifted, files of this machine included).
    enum class Place { Remote, TrustedLan, ThisComputer };

    /// Whether a script loaded from this URL counts as local (this machine, or an address on its network).
    static bool isLocalOrigin(const QUrl& scriptUrl);
    /// The place of the world the client is in. ThisComputer: connected and served from a loopback address, or loaded
    /// from a file here or from a web address on this computer (localhost, a loopback address). TrustedLan: served or
    /// loaded from an address on the LAN world allow list. Before the connection is made, and under the strict rule,
    /// Remote. Decided by the address the connection was made to, never by a name in a link.
    /// For a person's client only: in a server process this would be the server's own link to its domain server (a
    /// loopback address on one machine), which says nothing about a visitor. A server's engines take Remote from
    /// ScriptEngine::worldPlace(); no server code asks here.
    static Place worldPlace();
    /// Whether the world the client is in is a world of THIS COMPUTER: worldPlace() == Place::ThisComputer and nothing
    /// wider (a world on a trusted computer of the network is not local). What decides anything that names a file of
    /// this machine.
    static bool isWorldLocal();
    /// The world the client is in, from one read of the copy the domain handler keeps of its connection: `epoch` is
    /// the count of connections ended so far, `connection` the connection's id (0 while no world is known), `place`
    /// as worldPlace. `readable` is false when there is no node list to ask.
    struct World {
        bool readable { false };
        quint64 epoch { 0 };
        quint64 connection { 0 };
        Place place { Place::Remote };
    };
    static World world();
    /// The place of a world server at this address (the connected socket's): ThisComputer for a loopback address,
    /// TrustedLan for the address of a computer of a private network that is on the allow list and isn't one of this
    /// computer's own, Remote for every other. An IPv4 address carried in IPv6 counts as the IPv4 address.
    static Place placeOfWorldAddress(const QHostAddress& address, const QList<QHostAddress>& allowList);
    /// The place as a short word, the same wherever a place is part of a key (the script cache's rule key).
    static QString placeKey(Place place);

    /// The setting that holds the LAN world allow list: addresses of computers on the person's own network that they
    /// trust (Place::TrustedLan). Under "private/", so no world's script reads it and no script writes it (the app's
    /// own panels do).
    static const QString LAN_WORLD_ALLOW_LIST_SETTING;
    /// The environment variable that adds to it, read once at start (for test machines).
    static const char* LAN_WORLD_ALLOW_LIST_ENV;
    /// The addresses in these entries (separated by commas or spaces): each one IPv4 or IPv6 address of a computer
    /// on a private network (10/8, 172.16/12, 192.168/16, 100.64/10, IPv6 unique-local or site-local). Names, ranges,
    /// public, link-local, loopback (local anyway), multicast and reserved addresses are left out; refused gets a line
    /// for each one that is (not for loopback).
    static QList<QHostAddress> parseLanWorldAllowList(const QStringList& entries, QStringList* refused = nullptr);
    /// The allow list now: the environment's entries and the setting's, read each time (a change counts at the next
    /// decision; an entities engine keeps the lowest place its world has had until the world is loaded again).
    static QList<QHostAddress> lanWorldAllowList();
    /// The address of the world the client is connected to when it is on the person's network but not on the allow
    /// list (so it is judged as a world from the internet); a null address otherwise. For the line that says how to
    /// trust it, and for a control that adds it.
    static QHostAddress untrustedLanWorldAddress();
    /// The sentences for a builder when the world is an untrusted one of the person's network: what happened, why,
    /// and how to trust it (the environment variable; the setting is written by the app's own panels, as no script
    /// writes a private/ setting); empty otherwise.
    static QString untrustedLanWorldHint();
    /// Whether every script but the app's own is held to the rule (DARKRIDE_SCRIPT_NETWORK_STRICT=1).
    static bool isStrict();
    /// Whether a script's address is one of the app's own scripts: qrc, or a file in the app's scripts folder with both
    /// paths made canonical (links followed, "." and ".." resolved), so a path that only starts there doesn't count.
    static bool isAppScript(const QUrl& scriptUrl);
    /// Whether a script of this origin is held to the rule at all; false: it keeps every address. place: the world
    /// the script is judged in, worldPlace() for the one the client is in now, or the place the caller holds a script
    /// to (an entities engine, ScriptEngine::worldPlace), as in every judgement below. Only ThisComputer lifts the
    /// rule from a script that isn't local itself; a TrustedLan world's scripts are held to it. Every caller says the
    /// place: there is no default.
    static bool applies(const QUrl& origin, Place place);

    /// Loopback, link-local, private (RFC 1918), shared (100.64/10), unspecified, multicast, reserved: not public.
    static bool isPrivateAddress(const QHostAddress& address);
    /// A name that means this machine or its network by its spelling alone (localhost, *.local, a name without a dot).
    static bool isLocalHostName(const QString& host);

    /// Whether a script held to the rule in a world of this place may not reach this address: every address that
    /// isn't public; but for TrustedLan the address of a computer of a private network that is on the LAN world allow
    /// list now and isn't one of this computer's own. Loopback, link-local, unspecified, multicast and reserved
    /// addresses are refused before the list is asked.
    static bool isRefusedAddress(const QHostAddress& address, Place place);
    /// The judgement before any name lookup.
    static Decision check(const QUrl& target, const QUrl& origin, Place place);
    /// The judgement once the target's addresses are known: every one of them allowed (isRefusedAddress), or refused.
    static Decision checkAddresses(const QList<QHostAddress>& addresses, Place place);
    /// The whole judgement, lookup included. The callback runs on the context's thread: at once when no lookup is
    /// needed (so a request that was allowed yesterday goes out the same way today), later otherwise; never after
    /// the context is gone.
    static void decide(const QUrl& target, const QUrl& origin, QObject* context,
                       std::function<void(const Decision&)> callback, Place place);

    /// The whole judgement on the calling thread, with the name lookup waited for (for Script.include and
    /// Script.require, which wait for their download anyway); reason is set when refused.
    static bool decideBlocking(const QUrl& target, const QUrl& origin, QString& reason, Place place);

    /// A request judged by the decision goes to its checked address and no other (no second lookup of the name): the
    /// URL's host becomes that address, the Host header keeps the name (with a port that isn't the scheme's default),
    /// and an https or wss request checks its certificate against, and names itself in the handshake by, the name. A
    /// request to an address, or one the decision didn't look up, is left as it is.
    static void pin(QNetworkRequest& request, const Decision& decision);

    /// The line for the log when a request is refused.
    static QString refusalLine(const QUrl& origin, const QUrl& target, const QString& reason);
};

// an entities engine keeps the lowest place it has served and compares places as numbers (ScriptEngine::worldPlace)
static_assert(static_cast<int>(ScriptNetworkPolicy::Place::Remote) < static_cast<int>(ScriptNetworkPolicy::Place::TrustedLan) &&
              static_cast<int>(ScriptNetworkPolicy::Place::TrustedLan) < static_cast<int>(ScriptNetworkPolicy::Place::ThisComputer),
              "the places are ordered from the least to the most a world's scripts keep");

#endif // hifi_ScriptNetworkPolicy_h
