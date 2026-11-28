//
//  FileUtils.cpp
//  interface/src
//
//  Created by Stojce Slavkovski on 12/23/13.
//  Copyright 2013 High Fidelity, Inc.
//
//  Modified by Caitlyn Meeks on 12/24/19
//  Copyright 2019 Tivoli Cloud VR


#include "FileUtils.h"

#include <mutex>

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QProcess>
#include <QtCore/QProcessEnvironment>
#include <QtCore/QStandardPaths>
#include <QtCore/QUrl>
#include <QtCore/QTextStream>
#include <QtCore/QRegularExpression>
#include <QtCore/QFileSelector>
#include <QtGui/QDesktopServices>


#include "../SharedLogging.h"

const QStringList& FileUtils::getFileSelectors() {
    static std::once_flag once;
    static QStringList extraSelectors;
    std::call_once(once, [] {

#if defined(Q_OS_ANDROID)
        extraSelectors << "android_" HIFI_ANDROID_APP;
#endif

#if defined(USE_GLES)
        extraSelectors << "gles";
#endif

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        // the Qt 6 twins (+qt6/ folders) of the QML files that can't be written for both Qt 5 and Qt 6: the web
        // views (team/editor-ui/WEB-QT6-PLAN.md section 3). Qt 5 never looks in those folders
        extraSelectors << "qt6";
#endif

#ifndef Q_OS_ANDROID
        extraSelectors << "webengine";
#endif
    });
    return extraSelectors;

}

QString FileUtils::selectFile(const QString& path) {
    QFileSelector fileSelector;
    fileSelector.setExtraSelectors(FileUtils::getFileSelectors());
    QString result = fileSelector.select(path);
    if (path != result) {
        qDebug() << "Using" << result << "instead of" << path;
    }
    return result;
}


QString FileUtils::readFile(const QString& filename) {
    QFile file(filename);
    file.open(QFile::Text | QFile::ReadOnly);
    QString result;
    result.append(QTextStream(&file).readAll());
    return result;
}

#if (QT_VERSION < QT_VERSION_CHECK(5, 14, 0))
QStringList FileUtils::readLines(const QString& filename, QString::SplitBehavior splitBehavior) {
    return readFile(filename).split(QRegularExpression("[\\r\\n]"), QString::SkipEmptyParts);
}
#else
QStringList FileUtils::readLines(const QString& filename, Qt::SplitBehavior splitBehavior) {
    return readFile(filename).split(QRegularExpression("[\\r\\n]"), Qt::SkipEmptyParts);
}
#endif

void FileUtils::locateFile(const QString& filePath) {

    // adapted from
    // http://stackoverflow.com/questions/3490336/how-to-reveal-in-finder-or-show-in-explorer-with-qt
    // and
    // http://lynxline.com/show-in-finder-show-in-explorer/

    QFileInfo fileInfo(filePath);
    if (!fileInfo.exists()) {
        return;
    }

    bool success = false;
#ifdef Q_OS_MACOS
    QStringList args;
    args << "-e";
    args << "tell application \"Finder\"";
    args << "-e";
    args << "activate";
    args << "-e";
    args << "select POSIX file \"" + fileInfo.absoluteFilePath().toUtf8() + "\"";
    args << "-e";
    args << "end tell";
    success = QProcess::startDetached("osascript", args);
#endif

#ifdef Q_OS_WIN

    QStringList args;
    // don't send `select` command switch if `filePath` is folder
    if (!fileInfo.isDir()) {
        args << "/select,";
    }
    args += QDir::toNativeSeparators(fileInfo.absoluteFilePath().toUtf8());
    // Explorer is the person's own tool, not a part of Darkride: it is started without the one variable a Vulkan
    // start writes for Qt (QT_D3D_ADAPTER_INDEX, the 3D view's graphics card for Qt's own drawing), so nothing
    // started from Explorer later copies it. Everything else of the environment goes as it always did.
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.remove(QStringLiteral("QT_D3D_ADAPTER_INDEX"));
    QProcess explorer;
    explorer.setProgram("explorer");
    explorer.setArguments(args);
    explorer.setProcessEnvironment(environment);
    success = explorer.startDetached();

#endif

    // fallback, open enclosing folder
    if (!success) {
        const QString folder = fileInfo.path();
        QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
    }
}

QString FileUtils::standardPath(QString subfolder) {
    // standard path
    // Mac: ~/Library/Application Support/Interface
    // TIVOLI_APP_DATA_DIR (a walled-off test client's or a sandbox's own folder, as PathUtils::getAppDataPath reads it)
    // wins, so its logs and shader cache stay there and out of the user's own (2026-10-25)
    QString path = QString::fromLocal8Bit(qgetenv("TIVOLI_APP_DATA_DIR"));
    while (path.endsWith('/')) {
        path.chop(1);
    }
    if (path.isEmpty()) {
#ifdef Q_OS_ANDROID
        path = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
#else
        path = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
#endif
    }
    if (!subfolder.startsWith("/")) {
        subfolder.prepend("/");
    }
    if (!subfolder.endsWith("/")) {
        subfolder.append("/");
    }
    path.append(subfolder);
    QDir logDir(path);
    if (!logDir.exists(path)) {
        logDir.mkpath(path);
    }
    return path;
}

QString FileUtils::replaceDateTimeTokens(const QString& originalPath) {
    // Filter for specific tokens potentially present in the path:
    auto now = QDateTime::currentDateTime();
    QString path = originalPath;
    path.replace("{DATE}", now.date().toString("yyyyMMdd"));
    path.replace("{TIME}", now.time().toString("HHmm"));
    return path;
}


QString FileUtils::computeDocumentPath(const QString& originalPath) {
    // If the filename is relative, turn it into an absolute path relative to the document directory.
    QString path = originalPath;
    QFileInfo originalFileInfo(originalPath);
    if (originalFileInfo.isRelative()) {
        QString docsLocation = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
        path = docsLocation + "/" + originalPath;
    }
    return path;
}

bool FileUtils::canCreateFile(const QString& fullPath) {
    // If the file exists and we can't remove it, fail early
    QFileInfo fileInfo(fullPath);
    if (fileInfo.exists() && !QFile::remove(fullPath)) {
        qDebug(shared) << "unable to overwrite file '" << fullPath << "'";
        return false;
    }

    QString absolutePath = fileInfo.absolutePath();
    QDir dir(absolutePath);
    if (!dir.exists()) {
        if (!dir.mkpath(absolutePath)) {
            qDebug(shared) << "unable to create dir '" << absolutePath << "'";
            return false;
        }
    }
    return true;
}

QString FileUtils::getParentPath(const QString& fullPath) {
    return QFileInfo(fullPath).absoluteDir().canonicalPath();
}

bool FileUtils::exists(const QString& fileName) {
    return QFileInfo(fileName).exists();
}

bool FileUtils::isRelative(const QString& fileName) {
    return QFileInfo(fileName).isRelative();
}
