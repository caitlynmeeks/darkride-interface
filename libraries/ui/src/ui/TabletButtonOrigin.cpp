//
//  TabletButtonOrigin.cpp
//  libraries/ui/src/ui
//
//  Created by vr on 2026-11-26.
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "TabletButtonOrigin.h"

#include <QtCore/QDir>
#include <QtCore/QList>
#include <QtCore/QThread>
#include <QtCore/QUrl>
#include <QtCore/QVariant>

const QString TabletButtonOrigin::APP = "app";
const QString TabletButtonOrigin::VISITOR = "visitor";

namespace {
// what ScriptEngine::runInThread puts on each script's own thread: the script's address (QmlWebWindowClass reads it too)
const char* const THREAD_SCRIPT_PROPERTY = "scriptUrl";
// normalizeScriptURL's form for the app's own scripts: file:///~/<path under the app's scripts folder>
const QString FILE_SCHEME = "file";
const QString APP_SCRIPTS_PATH = "/~/";
// Home's heading, in characters (code points): a file name alone, or a host and a file name
const int HEADING_NAME_MAX = 60;
const int HEADING_HOST_MAX = 28;
const int HEADING_HOST_NAME_MAX = 29;   // 28 + " · " + 29 = 60
// a visitor's group always has a heading (an empty one is the app's own group)
const QString HEADING_FALLBACK = "Script";

// Plain text from an address part: no control, format (direction overrides, zero widths, isolates, tags) or line and
// paragraph separator characters, runs of white space as one space, trimmed; at most `max` characters, cut at the end
// (`keepEnd` false) or at the start (`keepEnd` true: a host keeps its right-hand end, the name it is registered under)
QString plainPart(const QString& text, int max, bool keepEnd) {
    QList<uint> kept;
    bool space = false;
    for (uint code : text.toUcs4()) {
        const auto category = QChar::category(code);
        if (category == QChar::Other_Control || category == QChar::Other_Format || category == QChar::Separator_Line ||
            category == QChar::Separator_Paragraph || category == QChar::Other_NotAssigned) {
            continue;
        }
        if (QChar::isSpace(code)) {
            space = !kept.isEmpty();
            continue;
        }
        if (space) {
            kept.append(' ');
            space = false;
        }
        kept.append(code);
    }
    const uint ELLIPSIS = 0x2026;
    if (kept.size() > max) {
        kept = keepEnd ? QList<uint>{ ELLIPSIS } + kept.mid(kept.size() - (max - 1))
                       : kept.mid(0, max - 1) + QList<uint>{ ELLIPSIS };
    }
    QString result;
    for (uint code : kept) {
        if (QChar::requiresSurrogates(code)) {
            result.append(QChar(QChar::highSurrogate(code)));
            result.append(QChar(QChar::lowSurrogate(code)));
        } else {
            result.append(QChar(code));
        }
    }
    return result;
}
}

TabletButtonOrigin TabletButtonOrigin::ofScript(const QString& scriptUrl) {
    const TabletButtonOrigin app { APP, QString(), QString() };
    if (scriptUrl.isEmpty()) {
        return app;   // no script on the thread: the app's C++ or its QML
    }
    const QUrl url(scriptUrl);
    if (url.scheme() == FILE_SCHEME && url.host().isEmpty()) {
        // cleaned first: file:///~/../x.js (or %2e%2e) expands to a file outside the app's scripts, so it is a visitor's
        const QString path = QDir::cleanPath(url.path(QUrl::FullyDecoded));
        if (path.startsWith(APP_SCRIPTS_PATH)) {
            return app;
        }
    }
    const QUrl key = url.adjusted(QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment);
    const QString host = key.host(QUrl::EncodeUnicode);   // an international name in its xn-- form: no look-alikes
    const QString fullHost = key.port() == -1 ? host : host + ":" + QString::number(key.port());
    QString heading;
    if (key.isLocalFile() || fullHost.isEmpty()) {
        // a file on this computer (its name only: the folders can hold the visitor's own name), or an asset (atp:)
        heading = plainPart(key.fileName(QUrl::FullyDecoded), HEADING_NAME_MAX, false);
    } else {
        const QString name = plainPart(key.fileName(QUrl::FullyDecoded), HEADING_HOST_NAME_MAX, false);
        const QString shownHost = plainPart(fullHost, HEADING_HOST_MAX, true);
        heading = name.isEmpty() ? shownHost : shownHost + QString(" %1 ").arg(QChar(0x00B7)) + name;
    }
    if (heading.isEmpty()) {
        heading = HEADING_FALLBACK;
    }
    return { VISITOR, key.toString(QUrl::FullyEncoded), heading };
}

TabletButtonOrigin TabletButtonOrigin::ofCallingThread() {
    return ofScript(QThread::currentThread()->property(THREAD_SCRIPT_PROPERTY).toString());
}

