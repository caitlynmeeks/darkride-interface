//
//  CollisionSource.h
//  interface/src/editor
//
//  Where a bake's source is (the Model's file, and its Collision Model's), and what that means for saving its shape.
//  A bake turns a model the builder's app has loaded into a file others can read, and the address it loads from can be
//  written by anyone with edit rights in the world. So the builder is asked first unless the source is shown to be
//  readable by everyone already: whatever isn't shown so counts as private or as the builder's own machine.
//
//  Apart from the app (the hosts rule and the network rule are given in) so it can be run alone.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_CollisionSource_h
#define hifi_CollisionSource_h

#include <functional>

#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QUrl>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QHostInfo>
#include <QtNetwork/QNetworkAccessManager>

#include "CollisionFetch.h"

namespace collisionsource {

enum class Kind {
    None,       // no address
    Public,     // everyone can read it: the world's own files, a public file on our hosts, a public web address
    Private,    // a tea: address, or a file on our hosts that a signed-out read doesn't get
    Local       // a file on this computer, an address on it or on its network, or anything not a web address
};

// The app's rules, given in: Darkride's own content hosts (NetworkingConstants::isOurContentHost) and the network
// rule's parts (ScriptNetworkPolicy::isPrivateAddress, isLocalHostName). lookup: a host name's addresses, empty when
// it has none; left empty, the system's lookup.
struct Rules {
    collisionfetch::Allowed isOurContentHost;
    std::function<bool(const QHostAddress&)> isPrivateAddress;
    std::function<bool(const QString&)> isLocalHostName;
    std::function<void(const QString&, QObject*, std::function<void(const QList<QHostAddress>&)>)> lookup;
};

// Judges one address. The answer never comes before this returns. Only two requests can go out: the signed-out read
// of a file on our own hosts, and a name lookup; the address itself is never fetched from anywhere else.
inline void judge(QNetworkAccessManager& manager, const QString& address, const Rules& rules, QObject* context,
                  std::function<void(Kind)> done) {
    auto answer = [context, done](Kind kind) {
        QMetaObject::invokeMethod(context, [done, kind] { done(kind); }, Qt::QueuedConnection);
    };
    const QUrl url(address.trimmed());
    const QString scheme = url.scheme().toLower();
    if (address.trimmed().isEmpty()) {
        return answer(Kind::None);
    }
    if (scheme == QLatin1String("atp")) {
        return answer(Kind::Public);    // the world's own files, which the world gives every visitor
    }
    if (scheme == QLatin1String("tea")) {
        return answer(Kind::Private);
    }
    if ((scheme != QLatin1String("http") && scheme != QLatin1String("https")) || url.host().isEmpty()) {
        return answer(Kind::Local);     // a file here, or nothing other visitors could load
    }
    if (rules.isOurContentHost(url)) {
        collisionfetch::isPublic(manager, url, rules.isOurContentHost, context, [done](bool isPublic) {
            done(isPublic ? Kind::Public : Kind::Private);
        });
        return;
    }
    const QString host = url.host().toLower();
    const QHostAddress literal(host);
    if (!literal.isNull()) {
        return answer(rules.isPrivateAddress(literal) ? Kind::Local : Kind::Public);
    }
    if (rules.isLocalHostName(host)) {
        return answer(Kind::Local);
    }
    // a name: public only when it has addresses and every one of them is public
    auto judged = [rules, done](const QList<QHostAddress>& addresses) {
        bool isPublic = !addresses.isEmpty();
        for (const QHostAddress& one : addresses) {
            isPublic = isPublic && !rules.isPrivateAddress(one);
        }
        done(isPublic ? Kind::Public : Kind::Local);
    };
    if (rules.lookup) {
        rules.lookup(host, context, judged);
    } else {
        QHostInfo::lookupHost(host, context, [judged](const QHostInfo& info) {
            judged(info.error() == QHostInfo::NoError ? info.addresses() : QList<QHostAddress>());
        });
    }
}

// what a press does with one Model, by its two sources
enum class Plan {
    Save,           // nothing to ask: saved as usual
    ToWorldFiles,   // a private source, and the builder may write the world's files: saved there, no question
    AskPublic,      // a private source and no such right: the shape would be a public file; asked first
    AskLocal        // a source on the builder's own computer or network: asked first, every time
};
inline Plan plan(Kind model, Kind collisionModel, bool canWriteWorldFiles) {
    if (model == Kind::Local || collisionModel == Kind::Local) {
        return Plan::AskLocal;
    }
    if (model == Kind::Private || collisionModel == Kind::Private) {
        return canWriteWorldFiles ? Plan::ToWorldFiles : Plan::AskPublic;
    }
    return Plan::Save;
}

}   // namespace collisionsource

#endif // hifi_CollisionSource_h
