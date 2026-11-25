//
//  MacWebEngineFolder.cpp
//  interface/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "MacWebEngineFolder.h"

#include <QtGlobal>

#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)

#include <dirent.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <sys/stat.h>
#include <unistd.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>

namespace {
    // the folder's place, from the running executable (<app>/Contents/MacOS/Darkride), as PathUtils::getRccPath finds
    // the resources: this runs before the application object, so QCoreApplication::applicationDirPath isn't there yet
    QString strayFolderPath() {
        char buffer[8192];
        uint32_t bufferSize = sizeof(buffer);
        if (_NSGetExecutablePath(buffer, &bufferSize) != 0) {
            return QString();
        }
        return QDir::cleanPath(QFileInfo(QString::fromUtf8(buffer))
                                   .dir()
                                   .absoluteFilePath("../Frameworks/QtWebEngineCore.framework/Versions/Resources"));
    }

    // true when the folder opened without following a link holds nothing but "." and ".."
    bool isEmptyRealFolder(const QByteArray& path) {
        const int fd = open(path.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0) {
            return false;
        }
        DIR* folder = fdopendir(fd);   // takes the descriptor: closedir closes it
        if (!folder) {
            close(fd);
            return false;
        }
        bool empty = true;
        while (struct dirent* entry = readdir(folder)) {
            const char* name = entry->d_name;
            if (!(name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0')))) {
                empty = false;
                break;
            }
        }
        closedir(folder);
        return empty;
    }
}

QString removeWebEngineStrayFolder() {
    const QString path = strayFolderPath();
    if (path.isEmpty()) {
        return QString();
    }
    const QByteArray nativePath = QFile::encodeName(path);
    struct stat info;
    // lstat: a link is seen as a link, never followed
    if (lstat(nativePath.constData(), &info) != 0 || !S_ISDIR(info.st_mode) || !isEmptyRealFolder(nativePath)) {
        return QString();
    }
    // rmdir only removes an empty folder, and never through a link; it fails quietly where the app can't be changed
    if (rmdir(nativePath.constData()) != 0) {
        return QString();
    }
    return QString("Removed the empty folder QtWebEngine's helpers made inside the app, so its code signature holds: %1")
        .arg(path);
}

#else

QString removeWebEngineStrayFolder() {
    return QString();
}

#endif
