//
//  UpdaterCommon.cpp
//  interface/src/updater
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "UpdaterCommon.h"

#include <QtCore/QStringList>

namespace UpdaterCommon {

namespace {
const int MAX_VERSION_PARTS = 4;
const int MAX_VERSION_NUMBER = 99999;
const QLatin1String GITHUB_RELEASES("/caitlynmeeks/darkride-interface/releases/");
} // namespace

QUrl filteredNotesUrl(const QUrl& url) {
    if (!url.isValid() || url.scheme() != QLatin1String("https") || !url.userInfo().isEmpty() || url.port() != -1) {
        return QUrl();
    }
    // no dot segments, plain or %2e-encoded (security n1): '.../releases/../../x' must not pass the path check below
    if (url.path(QUrl::FullyEncoded).contains(QLatin1String("%2e"), Qt::CaseInsensitive)) {
        return QUrl();
    }
    const QStringList segments = url.path(QUrl::FullyDecoded).split('/');
    if (segments.contains(QLatin1String("..")) || segments.contains(QLatin1String("."))) {
        return QUrl();
    }
    const QUrl u = url.adjusted(QUrl::NormalizePathSegments);
    const QString host = u.host().toLower();
    if (host == QLatin1String("darkride.ai") || host == QLatin1String("updates.darkride.ai")) {
        return u;
    }
    // the encoded path, so an encoded slash (%2F) can't make another path look like ours
    if (host == QLatin1String("github.com") && u.path(QUrl::FullyEncoded).startsWith(GITHUB_RELEASES)) {
        return u;
    }
    return QUrl();
}

bool parseVersion(const QString& text, QList<int>* numbers) {
    QList<int> parsed;
    const QStringList parts = text.split('.');
    if (text.isEmpty() || parts.size() > MAX_VERSION_PARTS) {
        if (numbers) {
            numbers->clear();
        }
        return false;
    }
    for (const QString& part : parts) {
        bool digitsOnly = !part.isEmpty() && part.size() <= 5;
        for (const QChar c : part) {
            digitsOnly = digitsOnly && c >= QLatin1Char('0') && c <= QLatin1Char('9');
        }
        if (!digitsOnly) {
            if (numbers) {
                numbers->clear();
            }
            return false;
        }
        const int n = part.toInt();
        if (n > MAX_VERSION_NUMBER) {
            if (numbers) {
                numbers->clear();
            }
            return false;
        }
        parsed.append(n);
    }
    if (numbers) {
        *numbers = parsed;
    }
    return true;
}

int compareVersions(const QString& a, const QString& b, bool* ok) {
    QList<int> pa, pb;
    const bool good = parseVersion(a, &pa) && parseVersion(b, &pb);
    if (ok) {
        *ok = good;
    }
    if (!good) {
        return 0;
    }
    for (int i = 0; i < MAX_VERSION_PARTS; ++i) {
        const int x = i < pa.size() ? pa[i] : 0;
        const int y = i < pb.size() ? pb[i] : 0;
        if (x != y) {
            return x < y ? -1 : 1;
        }
    }
    return 0;
}

bool versionLess(const QString& a, const QString& b) {
    bool ok = false;
    return compareVersions(a, b, &ok) < 0 && ok;
}

QString packageVersion(const QString& version) {
    QList<int> n;
    if (!parseVersion(version, &n)) {
        return QString();
    }
    while (n.size() < MAX_VERSION_PARTS) {
        n.append(0);
    }
    if (n[3] >= 100) {
        return QString();
    }
    return QStringLiteral("%1.%2.%3").arg(n[0]).arg(n[1]).arg(n[2] * 100 + n[3]);
}

MacPlace macPlace(const QString& bundlePath, bool parentWritable) {
    // the same order as before #514: a disk image (or another volume) and a translocated copy come first, since
    // moving the app into Applications fixes both whatever their folder's write access says
    if (bundlePath.startsWith(QLatin1String("/Volumes/")) || bundlePath.contains(QLatin1String("/AppTranslocation/"))) {
        return MacPlace::NotInApplications;
    }
    return parentWritable ? MacPlace::CanUpdate : MacPlace::NoWriteAccess;
}

} // namespace UpdaterCommon

// The build option DARKRIDE_UPDATER, written into the program file in BOTH states (as GraphicsBackendChoice.cpp does
// for the Vulkan options), so the package step reads a positive answer either way: a download (PRODUCTION) needs =1, and
// a program that shows neither is refused. Nothing reads it while the app runs.
extern "C" {
#if defined(_MSC_VER)
#pragma comment(linker, "/include:darkrideBuildSwitchUpdater")
extern const char darkrideBuildSwitchUpdater[];
#ifdef DARKRIDE_UPDATER_BACKEND
const char darkrideBuildSwitchUpdater[] = "DARKRIDE-BUILD-SWITCH UPDATER=1";
#else
const char darkrideBuildSwitchUpdater[] = "DARKRIDE-BUILD-SWITCH UPDATER=0";
#endif
#else
extern const char darkrideBuildSwitchUpdater[];
#ifdef DARKRIDE_UPDATER_BACKEND
__attribute__((used)) const char darkrideBuildSwitchUpdater[] = "DARKRIDE-BUILD-SWITCH UPDATER=1";
#else
__attribute__((used)) const char darkrideBuildSwitchUpdater[] = "DARKRIDE-BUILD-SWITCH UPDATER=0";
#endif
#endif
}
