//
//  PageLinks.h
//  libraries/ui/src/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  What the app takes from a web page's address: the hand-off every in-app web view makes on its first load
//  (OffscreenQmlSurface's urlHandler, then the app's canAcceptURL and acceptURL). A world's address, or a file whose
//  opening asks the visitor first (a script, an avatar, an avatar attachment). Nothing else: a page never reaches an
//  import that runs without a question (entities, a zip, a picture), and a kind the app learns to open later is
//  refused for pages until it is named here. A file dropped on the window or opened from a menu doesn't come this way.
//

#ifndef hifi_PageLinks_h
#define hifi_PageLinks_h

#include <QtCore/QString>
#include <QtCore/QUrl>

#include <NetworkingConstants.h>

namespace pagelinks {

// the endings the app asks about before it does anything (its askToLoadScript, askToSetAvatarUrl and
// askToWearAvatarAttachmentUrl), from the address's path in lower case
inline bool asksFirst(const QString& lowerPath) {
    return lowerPath.endsWith(QStringLiteral(".js")) || lowerPath.endsWith(QStringLiteral(".fst")) ||
           lowerPath.endsWith(QStringLiteral(".ava.json"));
}

// whether the app may take this address from a page at all; the app's own table still decides what it does with it
inline bool appTakes(const QString& address) {
    const QUrl url(address);
    if (!url.isValid()) {
        return false;
    }
    if (isWorldAddressScheme(url.scheme())) {
        return true;
    }
    return asksFirst(url.path().toLower());
}

}

#endif // hifi_PageLinks_h
