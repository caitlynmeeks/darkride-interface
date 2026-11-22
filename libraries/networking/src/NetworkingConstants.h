//
//  NetworkingConstants.h
//  libraries/networking/src
//
//  Created by Stephen Birarda on 2015-03-31.
//  Copyright 2015 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#ifndef hifi_NetworkingConstants_h
#define hifi_NetworkingConstants_h

#include <QtCore/QProcessEnvironment>
#include <QtCore/QUrl>

namespace NetworkingConstants {
    // If you want to use STAGING instead of STABLE,
    // links from the Domain Server web interface (like the connect account token generation)
    // will still point at stable unless you ALSO change the Domain Server Metaverse Server URL inside of:
    // <hifi repo>\domain-server\resources\web\js\shared.js

    // You can avoid changing that and still effectively use a connected domain on staging
    // if you manually generate a personal access token for the domains scope
    // at https://staging.highfidelity.com/user/tokens/new?for_domain_server=true

    const QUrl METAVERSE_SERVER_URL_STABLE { "https://vr.darkride.ai" };
    const QUrl METAVERSE_SERVER_URL_STAGING { "https://vr.darkride.ai" }; // staging not ready yet
    QUrl METAVERSE_SERVER_URL();

    // Darkride's own content hosts. The files host is files.<metaverse host> (a private file's login goes there and
    // nowhere else); the CDN is where the files host's public files are served from (it answers them with a redirect
    // there) and where the app's own avatars live; the builders' content host serves builders' public files, in a
    // domain of its own (the files host answers them with a redirect there). Code that asks "is this one of our
    // hosts" uses isOurContentHost, and a host is added here only.
    QString METAVERSE_FILES_HOST();
    const QString CDN_HOST { "cdn.darkride.ai" };
    const QString BUILDERS_CONTENT_HOST { "files.darkrideusercontent.com" };
    // the files host alone (the metaverse's scheme and port, no user name): the only host a private file's login goes to
    bool isMetaverseFilesHost(const QUrl& url);
    // the builders' content host alone (https, its default port, no user name, its exact name): public files only,
    // never sent a login
    bool isBuildersContentHost(const QUrl& url);
    // the files host, the CDN or the builders' content host (the last two: https, the default port, no user name)
    bool isOurContentHost(const QUrl& url);
}

const QString HIFI_URL_SCHEME_ABOUT = "about";
const QString URL_SCHEME_HIFI = "hifi";
const QString URL_SCHEME_HIFIAPP = "hifiapp";
const QString URL_SCHEME_DATA = "data";
const QString URL_SCHEME_QRC = "qrc";
const QString HIFI_URL_SCHEME_FILE = "file";
const QString HIFI_URL_SCHEME_HTTP = "http";
const QString HIFI_URL_SCHEME_HTTPS = "https";
const QString HIFI_URL_SCHEME_FTP = "ftp";
const QString URL_SCHEME_ATP = "atp";
const QString URL_SCHEME_TEA = "tea";
// A world's address also comes as tivoli:// (the app's old name: the website's world links, and a scheme the app
// registers) or darkride://. Both mean the same as hifi://.
const QString URL_SCHEME_TIVOLI = "tivoli";
const QString URL_SCHEME_DARKRIDE = "darkride";

inline bool isWorldAddressScheme(const QString& scheme) {
    return scheme == URL_SCHEME_HIFI || scheme == URL_SCHEME_TIVOLI || scheme == URL_SCHEME_DARKRIDE;
}

// a world address in any of those schemes, as hifi://; any other URL as it is
inline QUrl asHifiAddress(QUrl url) {
    if (url.scheme() != URL_SCHEME_HIFI && isWorldAddressScheme(url.scheme())) {
        url.setScheme(URL_SCHEME_HIFI);
    }
    return url;
}

const QStringList KNOWN_SCHEMES = QStringList()
    << "about"
    << "qrc"
    << "file"
    << "http"
    << "https"
    << "ftp"
    << "atp"
    << "tea";

#endif // hifi_NetworkingConstants_h
