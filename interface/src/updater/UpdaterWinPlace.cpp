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
#include <string>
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
// isn't exactly one, it's too big, it doesn't read, or its <metadata> names runtimes to install first (a
// <runtimeDependencies> with anything in it: Update.exe would download and run their installers, unchecked; security's
// read 2, Q4). Called only after the package's size and SHA-256 matched the signed ones (security's M5: nothing in an
// unverified package is opened).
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
            } else if (depth == 3 && inMetadata &&
                       reader.name().compare(QLatin1String("runtimeDependencies"), Qt::CaseInsensitive) == 0) {
                // any text in it, its children's included, is a runtime to install: refused (empty is fine)
                if (!reader.readElementText(QXmlStreamReader::IncludeChildElements).trimmed().isEmpty()) {
                    *why = QStringLiteral("package: it names runtimes to install first");
                    return QString();
                }
                --depth;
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
    result.place = rootWritable(result.root) ? Place::CanUpdate
                                             : Place::NoWriteAccess;   // #514's kind: ask whoever installed it
    return result;
}

bool rootWritable(const QString& root) {
    if (root.isEmpty()) {
        return false;
    }
    QTemporaryFile probe(QDir(root).filePath(QStringLiteral("darkride-write-check-XXXXXX")));
    if (!probe.open()) {
        return false;
    }
    probe.close();
    return probe.remove();   // made and removed, as Velopack tests it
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

#ifdef Q_OS_WIN

namespace {

std::wstring native(const QString& path) {
    return QDir::toNativeSeparators(path).toStdWString();
}

// What prepareHandOver() made, for startPreparedHandOver() at the very end of the quit. Written on the quit's helper
// thread, read on the main thread after that thread was waited for. The held handles stay open until the process ends.
struct Prepared {
    bool ready { false };
    std::wstring program;         // <root>\Update.exe
    std::wstring commandLine;     // the whole line, the program's path first, as CreateProcessW wants it
    std::wstring workingFolder;   // <root>
    std::vector<HANDLE> held;     // the private folder and both staged files: no write, no delete, no rename

    void release() {
        for (HANDLE h : held) {
            CloseHandle(h);
        }
        held.clear();
        ready = false;
        program.clear();
        commandLine.clear();
        workingFolder.clear();
    }
};
Prepared& prepared() {
    static Prepared p;
    return p;
}

// Opened without following a link and checked by its handle (a plain file, or a plain folder), with no write or delete
// sharing: from here until the handle closes nothing else can write, delete or rename it, and an open for writing
// somewhere else makes this fail. nullptr when it can't be held so.
HANDLE holdOpen(const QString& path, bool folder) {
    // a folder: listing rights, so its sharing counts (an attributes-only handle shares everything)
    const DWORD access = folder ? (FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES) : GENERIC_READ;
    const DWORD share = folder ? (FILE_SHARE_READ | FILE_SHARE_WRITE) : FILE_SHARE_READ;
    const DWORD flags = FILE_FLAG_OPEN_REPARSE_POINT | (folder ? FILE_FLAG_BACKUP_SEMANTICS : FILE_ATTRIBUTE_NORMAL);
    HANDLE h = CreateFileW(native(path).c_str(), access, share, nullptr, OPEN_EXISTING, flags, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return nullptr;
    }
    BY_HANDLE_FILE_INFORMATION info;
    const bool plain = GetFileInformationByHandle(h, &info) && !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
                       ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) == folder;
    if (!plain) {
        CloseHandle(h);
        return nullptr;
    }
    return h;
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

// An earlier run's leftovers: plain files and links go (a link itself, never what it names: clearFolder), then each
// folder entry left: RemoveDirectoryW takes an empty folder, a junction or a folder link itself, never what it names,
// and leaves a folder that still holds something. Nothing is ever looked into. false when something is still there.
bool removeLeftovers(const QString& folder) {
    clearFolder(folder);
    const QDir::Filters all = QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot;
    for (const QFileInfo& entry : QDir(folder).entryInfoList(all)) {
        RemoveDirectoryW(native(entry.absoluteFilePath()).c_str());   // fails, harmlessly, on anything else
    }
    return QDir(folder).entryInfoList(all).isEmpty();
}

// security's code read 1, item 5: an existing updates folder whose descriptor isn't the owner-only one (a profile
// restored from a backup, a tool that reset it). It is opened without following a link and held so it can't be renamed
// meanwhile, checked by its handle to be a plain folder this account owns, emptied (so no new descriptor is passed down
// to anything), and given the owner-only protected DACL through that handle; the caller reads it back. nullptr when
// done, else the log line's reason.
const char* makeOwnerOnlyAgain(const QString& folder, PSID user, const QString& sid) {
    HANDLE h = CreateFileW(native(folder).c_str(), READ_CONTROL | WRITE_DAC | FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return "folder: the updates folder's permissions aren't Darkride's and can't be set again";
    }
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(h, &info) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
        !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        CloseHandle(h);
        return "folder: the updates folder isn't a plain folder";
    }
    PSID owner = nullptr;
    PSECURITY_DESCRIPTOR current = nullptr;
    const bool owned = GetSecurityInfo(h, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION, &owner, nullptr, nullptr, nullptr,
                                       &current) == ERROR_SUCCESS &&
                       owner && EqualSid(owner, user);
    LocalFree(current);
    if (!owned) {
        CloseHandle(h);
        return "folder: the updates folder belongs to another account (removing it may need an administrator)";
    }
    if (!removeLeftovers(folder)) {
        CloseHandle(h);
        return "folder: something inside the updates folder can't be removed";
    }
    PSECURITY_DESCRIPTOR sd = nullptr;
    BOOL present = FALSE;
    BOOL defaulted = FALSE;
    PACL dacl = nullptr;
    const QString sddl = QStringLiteral("D:P(A;OICI;FA;;;%1)").arg(sid);
    const bool set =
        ConvertStringSecurityDescriptorToSecurityDescriptorW(native(sddl).c_str(), SDDL_REVISION_1, &sd, nullptr) &&
        GetSecurityDescriptorDacl(sd, &present, &dacl, &defaulted) && present && dacl &&
        SetSecurityInfo(h, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr,
                        nullptr, dacl, nullptr) == ERROR_SUCCESS;
    LocalFree(sd);
    CloseHandle(h);
    return set ? nullptr : "folder: the updates folder's permissions aren't Darkride's and can't be set again";
}

// At the hand-over (security's code read 1, item 6): the folder is still the private one makePrivateFolder made: the
// same path, no folder on the way a reparse point, the owner-only descriptor.
bool folderStillPrivate(const QString& folder, const QString& packId, QString* why) {
    const QString base = localAppData();
    const QString darkride = base + QLatin1Char('/') + packId;
    const QString updates = darkride + QStringLiteral("/updates");
    if (base.isEmpty() || QDir::cleanPath(folder).compare(QDir::cleanPath(updates), Qt::CaseInsensitive) != 0) {
        *why = QStringLiteral("folder: not the private folder");
        return false;
    }
    if (look(darkride) != Look::PlainFolder || look(updates) != Look::PlainFolder) {
        *why = QStringLiteral("folder: a folder on the way isn't a plain folder any more");
        return false;
    }
    PSID user = nullptr;
    const bool good = !userSid(&user).isEmpty() && user && ownerOnly(updates, user);
    LocalFree(user);
    if (!good) {
        *why = QStringLiteral("folder: not the owner-only descriptor any more");
        return false;
    }
    return true;
}

} // namespace

Folder makePrivateFolder(const QString& packId) {
    Folder result;
    if (!UpdaterFeed::packIdOk(packId)) {
        result.refused = true;
        result.why = QStringLiteral("no package id");
        return result;
    }
    const QString base = localAppData();
    if (base.isEmpty()) {
        result.why = QStringLiteral("no LocalAppData");
        return result;
    }
    const QString darkride = base + QLatin1Char('/') + packId;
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
        return refuse("folder: the app's folder (named by the package id) isn't a plain folder");
    }
    if (l == Look::Missing && !CreateDirectoryW(native(darkride).c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
        result.why = QStringLiteral("folder: can't make the app's folder (named by the package id)");
        LocalFree(user);
        return result;
    }
    if (look(darkride) != Look::PlainFolder) {
        return refuse("folder: the app's folder (named by the package id) isn't a plain folder");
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
    // a refusal the person can clear: the reason, then what to do (mary's error guidelines; security's item 5); the
    // folder is named by the package id, as the path is
    auto refuseWithStep = [&](const char* why) {
        refuse(why);
        result.why += QStringLiteral("; remove the updates folder in %1's folder in the local app data folder, "
                                     "then check for updates again").arg(packId);
        return result;
    };
    if (!ownerOnly(updates, user)) {
        if (const char* problem = makeOwnerOnlyAgain(updates, user, sid)) {
            return refuseWithStep(problem);
        }
        if (!ownerOnly(updates, user)) {
            return refuseWithStep("folder: the updates folder's permissions didn't read back as Darkride's");
        }
    }
    if (!removeLeftovers(updates)) {   // an earlier run's
        return refuseWithStep("folder: something inside the updates folder can't be removed");
    }
    LocalFree(user);
    result.ok = true;
    result.path = updates;
    return result;
}

void clearPrivateFolder(const QString& packId) {
    const QString base = localAppData();
    if (base.isEmpty() || !UpdaterFeed::packIdOk(packId)) {
        return;
    }
    const QString darkride = base + QLatin1Char('/') + packId;
    const QString updates = darkride + QStringLiteral("/updates");
    if (look(darkride) == Look::PlainFolder && look(updates) == Look::PlainFolder) {
        clearFolder(updates);   // plain files and links only, never through one
    }
}

HandOver prepareHandOver(const QString& root, const QString& folder, const QString& packId,
                         const UpdaterFeed::Result& found, bool relaunch, QString* why) {
    Prepared& p = prepared();
    p.release();   // only one hand-over a run; a leftover never starts
    if (!UpdaterFeed::packIdOk(packId)) {
        *why = QStringLiteral("no package id");
        return HandOver::NotStarted;
    }
    if (root.isEmpty() || folder.isEmpty() || found.files.size() != 2) {
        *why = QStringLiteral("nothing staged");
        return HandOver::NotStarted;
    }
    const QString program = QDir(root).filePath(QStringLiteral("Update.exe"));
    const QFileInfo programInfo(program);
    if (!programInfo.isFile() || programInfo.isSymLink()) {
        *why = QStringLiteral("the installer (Update.exe) isn't in the install folder");
        return HandOver::NotStarted;
    }
    if (!rootWritable(root)) {
        *why = QStringLiteral("this account can't write the install folder any more");
        return HandOver::CannotWriteHere;
    }
    // held from here until the process ends: the folder first, so it can't be renamed with the files in it
    HANDLE folderHandle = holdOpen(folder, true);
    if (!folderHandle) {
        *why = QStringLiteral("folder: the private folder can't be held");
        return HandOver::FilesChanged;
    }
    p.held.push_back(folderHandle);
    for (int i = 0; i < found.files.size(); ++i) {
        HANDLE file = holdOpen(QDir(folder).filePath(found.files[i].name), false);
        if (!file) {
            p.release();
            *why = i == 0 ? QStringLiteral("the staged package can't be held (gone, a link, or open for writing)")
                          : QStringLiteral("the staged releases list can't be held (gone, a link, or open for writing)");
            return HandOver::FilesChanged;
        }
        p.held.push_back(file);
    }
    // now that nothing can change them: the folder is still the private one, and both files hash as signed
    if (!folderStillPrivate(folder, packId, why) || !stagedFilesUnchanged(folder, found, why)) {
        p.release();
        return HandOver::FilesChanged;
    }
    const QString package = QDir(folder).filePath(found.files[0].name);
    if (program.contains(QLatin1Char('"')) || package.contains(QLatin1Char('"'))) {   // Windows paths can't hold one
        p.release();
        *why = QStringLiteral("a path with a quote in it");
        return HandOver::NotStarted;
    }
    // windowsLab's line (VELOPACK-APPLY-FACTS-1207.md): --silent, so a failure shows none of Velopack's own boxes (the
    // next start says it didn't install, in our words); always --package, since apply never reads the feed and would
    // otherwise pick the newest package it finds; --norestart unless the person pressed Restart to Update
    p.program = native(program);
    p.commandLine = L"\"" + p.program + L"\" apply --silent --waitPid " + std::to_wstring(GetCurrentProcessId()) +
                    L" --package \"" + native(package) + L"\"" + (relaunch ? L"" : L" --norestart");
    p.workingFolder = native(root);
    p.ready = true;
    *why = relaunch ? QStringLiteral("prepared; Darkride opens again after it installs")
                    : QStringLiteral("prepared; it installs after Darkride closes");
    return HandOver::Prepared;
}

bool startPreparedHandOver(QString* why) {
    Prepared& p = prepared();
    if (!p.ready) {
        why->clear();
        return false;
    }
    p.ready = false;   // once
    STARTUPINFOW startup;
    ZeroMemory(&startup, sizeof(startup));
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process;
    ZeroMemory(&process, sizeof(process));
    // the program by its full path (no search), no shell, no handle passed on (the held ones close with this process),
    // no console window, this process's environment, and <root> as its folder: never current\, which it renames.
    // First outside any job Darkride was started in: a terminal, an IDE or another program's launcher may hold it in a
    // job that ends every process in it when that program closes, which would end Update.exe before it installs. A job
    // that doesn't allow leaving it refuses with ERROR_ACCESS_DENIED; then, once, the same start inside it, as before
    // (security's T1-T3: this is the only start that asks to leave a job; nothing here makes or changes one).
    auto start = [&](DWORD flags, DWORD* error) {
        std::vector<wchar_t> line(p.commandLine.begin(), p.commandLine.end());
        line.push_back(L'\0');   // CreateProcessW may write into the line: a fresh copy for each call
        ZeroMemory(&process, sizeof(process));
        const BOOL ok = CreateProcessW(p.program.c_str(), line.data(), nullptr, nullptr, FALSE, flags, nullptr,
                                       p.workingFolder.c_str(), &startup, &process);
        *error = ok ? 0 : GetLastError();   // read straight after the call
        return ok != FALSE;
    };
    DWORD error = 0;
    bool outside = start(CREATE_NO_WINDOW | CREATE_BREAKAWAY_FROM_JOB, &error);
    bool started = outside;
    if (!started && error == ERROR_ACCESS_DENIED) {
        started = start(CREATE_NO_WINDOW, &error);
    }
    if (!started) {
        *why = QStringLiteral("Update.exe didn't start (Windows error %1)").arg(error);
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    // one plain line for the log (security's T5), never a path: which way it started
    BOOL inJob = FALSE;
    const bool knowsJob = IsProcessInJob(GetCurrentProcess(), nullptr, &inJob) != FALSE;
    if (!outside) {
        *why = QStringLiteral("Update.exe started inside the job Darkride was started in (that job doesn't allow "
                              "leaving it: if the program that started Darkride closes first, the update may not "
                              "install)");
    } else if (knowsJob && inJob) {
        *why = QStringLiteral("Update.exe started outside the job Darkride was started in");
    } else {
        *why = QStringLiteral("Update.exe started");
    }
    return true;
}

#else

Folder makePrivateFolder(const QString& packId) {
    Q_UNUSED(packId);
    Folder result;
    result.why = QStringLiteral("folder: Windows only");
    return result;
}

void clearPrivateFolder(const QString& packId) {
    Q_UNUSED(packId);
}

// The checks that aren't Windows API, in the same order, for the unit tests; nothing is ever started.
HandOver prepareHandOver(const QString& root, const QString& folder, const QString& packId,
                         const UpdaterFeed::Result& found, bool relaunch, QString* why) {
    Q_UNUSED(relaunch);
    if (!UpdaterFeed::packIdOk(packId)) {
        *why = QStringLiteral("no package id");
        return HandOver::NotStarted;
    }
    if (root.isEmpty() || folder.isEmpty() || found.files.size() != 2) {
        *why = QStringLiteral("nothing staged");
        return HandOver::NotStarted;
    }
    const QFileInfo programInfo(QDir(root).filePath(QStringLiteral("Update.exe")));
    if (!programInfo.isFile() || programInfo.isSymLink()) {
        *why = QStringLiteral("the installer (Update.exe) isn't in the install folder");
        return HandOver::NotStarted;
    }
    if (!rootWritable(root)) {
        *why = QStringLiteral("this account can't write the install folder any more");
        return HandOver::CannotWriteHere;
    }
    if (!stagedFilesUnchanged(folder, found, why)) {
        return HandOver::FilesChanged;
    }
    *why = QStringLiteral("Windows only");
    return HandOver::NotStarted;
}

bool startPreparedHandOver(QString* why) {
    why->clear();
    return false;
}

#endif // Q_OS_WIN

} // namespace UpdaterWinPlace

#endif // DARKRIDE_UPDATER_FEED
