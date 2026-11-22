//
//  NetworkingConstants.cpp
//  libraries/networking/src
//
//  Created by Seth Alves on 2018-2-28.
//  Copyright 2018 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "NetworkingConstants.h"

namespace NetworkingConstants {
    // You can change the return of this function if you want to use a custom metaverse URL at compile time
    // or you can pass a custom URL via the env variable
    QUrl METAVERSE_SERVER_URL() {
        const QString HIFI_METAVERSE_URL_ENV = "HIFI_METAVERSE_URL";
        const QUrl serverURL = QProcessEnvironment::systemEnvironment().contains(HIFI_METAVERSE_URL_ENV)
            ? QUrl(QProcessEnvironment::systemEnvironment().value(HIFI_METAVERSE_URL_ENV))
            : METAVERSE_SERVER_URL_STABLE;
        return serverURL;
    };

    QString METAVERSE_FILES_HOST() {
        return "files." + METAVERSE_SERVER_URL().host();
    }

    bool isMetaverseFilesHost(const QUrl& url) {
        const QUrl metaverse = METAVERSE_SERVER_URL();
        return url.isValid() && url.userInfo().isEmpty() && url.scheme() == metaverse.scheme() &&
            url.port() == metaverse.port() && url.host().compare(METAVERSE_FILES_HOST(), Qt::CaseInsensitive) == 0;
    }

    // https on its default port, no user name, exactly this host
    static bool isHttpsHost(const QUrl& url, const QString& host) {
        return url.isValid() && url.userInfo().isEmpty() && url.scheme().compare("https", Qt::CaseInsensitive) == 0 &&
            (url.port() == -1 || url.port() == 443) && url.host().compare(host, Qt::CaseInsensitive) == 0;
    }

    bool isBuildersContentHost(const QUrl& url) {
        return isHttpsHost(url, BUILDERS_CONTENT_HOST);
    }

    bool isOurContentHost(const QUrl& url) {
        return isMetaverseFilesHost(url) || isHttpsHost(url, CDN_HOST) || isBuildersContentHost(url);
    }
}
