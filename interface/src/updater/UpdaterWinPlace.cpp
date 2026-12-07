//
//  UpdaterWinPlace.cpp
//  interface/src/updater
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "UpdaterWinPlace.h"

#ifdef DARKRIDE_UPDATER_FEED // the Windows app and the updater's tests only (CMake); nothing in other builds

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSet>
#include <QtCore/QTemporaryFile>
#include <QtCore/QXmlStreamReader>

#include <quazip/quazip.h>
#include <quazip/quazipfile.h>

#include "UpdaterFetch.h"

#ifdef Q_OS_WIN
#include <vector>

#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <shlobj.h>
#endif

namespace UpdaterWinPlace {

namespace {

const qint64 MAX_RELEASES_LIST_BYTES = 1024 * 1024;   // Velopack's list for one package is a few hundred bytes
const qint64 MAX_NUSPEC_BYTES = 256 * 1024;

// The package's own version: the <version> in <metadata> of its one .nuspec at the zip's top level. Empty when there
// isn't exactly one, it's too big, or it doesn't read. Called only after the package's size and SHA-256 matched the
// signed ones (security's M5: nothing in an unverified package is opened).
QString nuspecVersion(const QString& nupkgPath, QString* why) {
    QuaZip zip(nupkgPath);
    if (!zip.open(QuaZip::mdUnzip)) {
        *why = QStringLiteral("package: not a zip");
        return QString();
    }
    QString nuspecName;
    int count = 0;
    for (bool more = zip.goToFirstFile(); more; more = zip.goToNextFile()) {
        const QString name = zip.getCurrentFileName();
        if (name.endsWith(QLatin1String(".nuspec"), Qt::CaseInsensitive) && !name.contains(QLatin1Char('/')) &&
            !name.contains(QLatin1Char('\\'))) {
            nuspecName = name;
            ++count;
        }
    }
    if (count != 1 || !zip.setCurrentFile(nuspecName)) {
        *why = QStringLiteral("package: not exactly one manifest");
        return QString();
    }
    QuaZipFile entry(&zip);
    if (!entry.open(QIODevice::ReadOnly) || entry.usize() > MAX_NUSPEC_BYTES) {
        *why = QStringLiteral("package: manifest unreadable or too big");
        return QString();
    }
    const QByteArray xml = entry.read(MAX_NUSPEC_BYTES + 1);
    entry.close();
    QXmlStreamReader reader(xml);
    QString version;
    int depth = 0;
    bool inMetadata = false;
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isStartElement()) {
            ++depth;
            if (depth == 2 && reader.name() == QLatin1String("metadata")) {
                inMetadata = true;
            } else if (depth == 3 && inMetadata && reader.name() == QLatin1String("version")) {
                if (!version.isEmpty()) {
                    *why = QStringLiteral("package: two versions in the manifest");
                    return QString();
                }
                version = reader.readElementText().trimmed();
                --depth;   // readElementText ends on the end element
            }
        } else if (reader.isEndElement()) {
            if (depth == 2) {
                inMetadata = false;
            }
            --depth;
        }
    }
    if (reader.hasError() || version.isEmpty()) {
        *why = QStringLiteral("package: manifest has no version");
        return QString();
    }
    return version;
}

} // namespace

InstallPlace findInstallPlace(const QString& exePath) {
    InstallPlace result;
    const QFileInfo exe(exePath);
    const QDir current = exe.absoluteDir();
    if (!exe.isFile() || current.dirName().compare(QLatin1String("current"), Qt::CaseInsensitive) != 0) {
        return result;   // NotInstalled
    }
    QDir root = current;
    if (!root.cdUp()) {
        return result;
    }
    const QFileInfo update(root.filePath(QStringLiteral("Update.exe")));
    if (!update.isFile() || update.isSymLink()) {
        return result;
    }
    result.root = root.absolutePath();
    QTemporaryFile probe(root.filePath(QStringLiteral("darkride-write-check-XXXXXX")));
    if (!probe.open()) {
        result.place = Place::NoWriteAccess;   // #514's kind: ask whoever installed it
        return result;
    }
    probe.close();   // removed with the object
    result.place = Place::CanUpdate;
    return result;
}

void clearFolder(const QString& folder) {
    if (folder.isEmpty()) {
        return;
    }
    const QFileInfoList entries =
        QDir(folder).entryInfoList(QDir::Files | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    for (const QFileInfo& entry : entries) {
        if (entry.isFile() || entry.isSymLink()) {
            QFile::remove(entry.absoluteFilePath());   // a link is removed itself, never what it names
        }
    }
}

bool releasesListMatches(const QByteArray& json, const QString& nupkgName, const QString& package, qint64 size,
                         const QByteArray& sha256, QString* why) {
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) {
        *why = QStringLiteral("releases list: not JSON");
        return false;
    }
    const QJsonValue assets = doc.object().value(QLatin1String("Assets"));
    if (!assets.isArray() || assets.toArray().size() != 1 || !assets.toArray().at(0).isObject()) {
        *why = QStringLiteral("releases list: not exactly one package");
        return false;
    }
    const QJsonObject a = assets.toArray().at(0).toObject();
    if (a.value(QLatin1String("Type")).toString() != QLatin1String("Full")) {
        *why = QStringLiteral("releases list: not a full package");
        return false;
    }
    if (a.value(QLatin1String("FileName")).toString() != nupkgName) {   // exact: no path, no other name
        *why = QStringLiteral("releases list: another file name");
        return false;
    }
    if (a.value(QLatin1String("Version")).toString() != package) {
        *why = QStringLiteral("releases list: another version");
        return false;
    }
    const QJsonValue sizeValue = a.value(QLatin1String("Size"));
    // compared as doubles, never converted to an integer first (security's code read 1, item 7: an out-of-range
    // double to qint64 is undefined); the signed size is at most MAX_PACKAGE_BYTES, which a double holds exactly
    if (!sizeValue.isDouble() || sizeValue.toDouble() != double(size)) {
        *why = QStringLiteral("releases list: another size");
        return false;
    }
    if (QByteArray::fromHex(a.value(QLatin1String("SHA256")).toString().toLatin1()) != sha256 || sha256.size() != 32) {
        *why = QStringLiteral("releases list: another SHA-256");
        return false;
    }
    return true;
}

Staged stage(const QString& folder, const UpdaterFeed::Result& found) {
    Staged result;
    if (found.files.size() != 2) {
        result.why = QStringLiteral("not two files");
        return result;
    }
    const UpdaterFeed::File& nupkg = found.files[0];
    const UpdaterFeed::File& releases = found.files[1];
    // exactly the two verified files, plain, nothing else (no other package: no delta can come into it)
    const QFileInfoList entries = QDir(folder).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System |
                                                             QDir::NoDotAndDotDot);
    QSet<QString> names;
    for (const QFileInfo& entry : entries) {
        if (!entry.isFile() || entry.isSymLink()) {
            result.why = QStringLiteral("folder: something that isn't a plain file");
            return result;
        }
        names.insert(entry.fileName());
    }
    if (names != QSet<QString>{ nupkg.name, releases.name }) {
        result.why = QStringLiteral("folder: not exactly the two files");
        return result;
    }
    QFile list(QDir(folder).filePath(releases.name));
    if (releases.size > MAX_RELEASES_LIST_BYTES || !list.open(QIODevice::ReadOnly)) {
        result.why = QStringLiteral("releases list: too big or unreadable");
        return result;
    }
    const QByteArray json = list.read(MAX_RELEASES_LIST_BYTES + 1);
    list.close();
    if (!releasesListMatches(json, nupkg.name, found.package, nupkg.size, nupkg.sha256, &result.why)) {
        return result;
    }
    const QString version = nuspecVersion(QDir(folder).filePath(nupkg.name), &result.why);
    if (version.isEmpty()) {
        return result;
    }
    if (version != found.package) {
        result.why = QStringLiteral("package: its own version isn't the signed one");
        return result;
    }
    result.ok = true;
    result.why = QStringLiteral("staged");
    return result;
}

bool stagedFilesUnchanged(const QString& folder, const UpdaterFeed::Result& found, QString* why) {
    if (found.files.size() != 2) {
        *why = QStringLiteral("not two files");
        return false;
    }
    for (int i = 0; i < found.files.size(); ++i) {
        const UpdaterFeed::File& f = found.files[i];
        if (!UpdaterFetch::fileMatches(QDir(folder).filePath(f.name), f.size, f.sha256)) {
            *why = i == 0 ? QStringLiteral("the staged package changed since it was checked")
                          : QStringLiteral("the staged releases list changed since it was checked");
            return false;
        }
    }
    *why = QStringLiteral("unchanged");
    return true;
}

HandOver handOver(const QString& root, const QString& folder, const UpdaterFeed::Result& found, bool relaunch) {
    // security's M5: Ready can last days, so both staged files are hashed again right before
    QString why;
    if (!stagedFilesUnchanged(folder, found, &why)) {
        return HandOver::FilesChanged;
    }
    // NOT WRITTEN YET: Velopack's apply of a local folder (Update.exe by the full path root\Update.exe, its arguments
    // compiled constants and the staged folder's path; security's S6), waiting for windowsLab's facts on its command
    // line. Until then nothing is started, and the update stays Ready.
    Q_UNUSED(root);
    Q_UNUSED(relaunch);
    return HandOver::NotStarted;
}

#ifdef Q_OS_WIN

namespace {

std::wstring native(const QString& path) {
    return QDir::toNativeSeparators(path).toStdWString();
}

QString localAppData() {
    PWSTR path = nullptr;
    QString result;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &path)) && path) {
        result = QDir::fromNativeSeparators(QString::fromWCharArray(path));
    }
    CoTaskMemFree(path);
    return result;
}

// The signed-in user's SID, as text ("S-1-5-21-...") and as a SID the caller frees with LocalFree.
QString userSid(PSID* sid) {
    *sid = nullptr;
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return QString();
    }
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::vector<BYTE> buffer(size);
    QString text;
    if (size > 0 && GetTokenInformation(token, TokenUser, buffer.data(), size, &size)) {
        LPWSTR string = nullptr;
        if (ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid, &string)) {
            text = QString::fromWCharArray(string);
            LocalFree(string);
            if (!ConvertStringSidToSidW(native(text).c_str(), sid)) {
                text.clear();
            }
        }
    }
    CloseHandle(token);
    return text;
}

enum class Look { Missing, PlainFolder, NotPlain };

// Looked at without following it (FILE_FLAG_OPEN_REPARSE_POINT): a reparse point (a junction, a link) or anything but
// a folder is NotPlain.
Look look(const QString& path) {
    HANDLE h = CreateFileW(native(path).c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        return (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) ? Look::Missing : Look::NotPlain;
    }
    BY_HANDLE_FILE_INFORMATION info;
    const bool read = GetFileInformationByHandle(h, &info) != 0;
    CloseHandle(h);
    if (!read || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        return Look::NotPlain;
    }
    return Look::PlainFolder;
}

// security's S2: the owner is the user, the DACL is protected and holds exactly one ACE: allow, full access,
// inherited by files and folders, for the user. Anything else (an inherited ACE, another SID, a deny) = false.
bool ownerOnly(const QString& path, PSID user) {
    PSID owner = nullptr;
    PACL dacl = nullptr;
    PSECURITY_DESCRIPTOR sd = nullptr;
    std::wstring name = native(path);
    if (GetNamedSecurityInfoW(name.data(), SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                              &owner, nullptr, &dacl, nullptr, &sd) != ERROR_SUCCESS) {
        return false;
    }
    SECURITY_DESCRIPTOR_CONTROL control = 0;
    DWORD revision = 0;
    bool good = GetSecurityDescriptorControl(sd, &control, &revision) && (control & SE_DACL_PROTECTED) && owner &&
                EqualSid(owner, user) && dacl && dacl->AceCount == 1;
    if (good) {
        void* ace = nullptr;
        good = GetAce(dacl, 0, &ace) != 0;
        if (good) {
            const ACE_HEADER* header = static_cast<const ACE_HEADER*>(ace);
            const ACCESS_ALLOWED_ACE* allowed = static_cast<const ACCESS_ALLOWED_ACE*>(ace);
            const BYTE inherit = OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE;
            good = header->AceType == ACCESS_ALLOWED_ACE_TYPE && (header->AceFlags & inherit) == inherit &&
                   !(header->AceFlags & (INHERIT_ONLY_ACE | INHERITED_ACE)) && allowed->Mask == FILE_ALL_ACCESS &&
                   EqualSid(const_cast<DWORD*>(&allowed->SidStart), user);
        }
    }
    LocalFree(sd);
    return good;
}

} // namespace

Folder makePrivateFolder() {
    Folder result;
    const QString base = localAppData();
    if (base.isEmpty()) {
        result.why = QStringLiteral("no LocalAppData");
        return result;
    }
    const QString darkride = base + QStringLiteral("/Darkride");
    const QString updates = darkride + QStringLiteral("/updates");
    PSID user = nullptr;
    const QString sid = userSid(&user);
    if (sid.isEmpty() || !user) {
        result.why = QStringLiteral("no user SID");
        return result;
    }
    auto refuse = [&](const char* why) {
        result.refused = true;
        result.why = QString::fromLatin1(why);
        LocalFree(user);
        return result;
    };
    // the app's own folder: made if missing (an ordinary one); never a reparse point
    Look l = look(darkride);
    if (l == Look::NotPlain) {
        return refuse("folder: the Darkride folder isn't a plain folder");
    }
    if (l == Look::Missing && !CreateDirectoryW(native(darkride).c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
        result.why = QStringLiteral("folder: can't make the Darkride folder");
        LocalFree(user);
        return result;
    }
    if (look(darkride) != Look::PlainFolder) {
        return refuse("folder: the Darkride folder isn't a plain folder");
    }
    // the updates folder: made with its descriptor given at CreateDirectory (no moment with an inherited one)
    l = look(updates);
    if (l == Look::NotPlain) {
        return refuse("folder: the updates folder isn't a plain folder");
    }
    if (l == Look::Missing) {
        const QString sddl = QStringLiteral("O:%1D:P(A;OICI;FA;;;%1)").arg(sid);
        PSECURITY_DESCRIPTOR sd = nullptr;
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(native(sddl).c_str(), SDDL_REVISION_1, &sd, nullptr)) {
            result.why = QStringLiteral("folder: no descriptor");
            LocalFree(user);
            return result;
        }
        SECURITY_ATTRIBUTES attributes { sizeof(SECURITY_ATTRIBUTES), sd, FALSE };
        const bool made = CreateDirectoryW(native(updates).c_str(), &attributes) != 0;
        const DWORD error = made ? 0 : GetLastError();
        LocalFree(sd);
        if (!made) {
            if (error == ERROR_ALREADY_EXISTS) {
                return refuse("folder: the updates folder appeared meanwhile");
            }
            result.why = QStringLiteral("folder: can't make the updates folder");
            LocalFree(user);
            return result;
        }
    }
    if (look(updates) != Look::PlainFolder) {
        return refuse("folder: the updates folder isn't a plain folder");
    }
    if (!ownerOnly(updates, user)) {
        return refuse("folder: not the owner-only descriptor");
    }
    LocalFree(user);
    clearFolder(updates);   // an earlier run's leftovers
    result.ok = true;
    result.path = updates;
    return result;
}

#else

Folder makePrivateFolder() {
    Folder result;
    result.why = QStringLiteral("folder: Windows only");
    return result;
}

#endif // Q_OS_WIN

} // namespace UpdaterWinPlace

#endif // DARKRIDE_UPDATER_FEED
