//
//  UpdaterWinPlaceTests.cpp
//  tests/updater-fetch/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

// The Windows updater's file side that isn't Windows API (interface/src/updater/UpdaterWinPlace.cpp): the install
// place, the staging checks with a real zip made here, Velopack's release list, and clearing the private folder. Files
// only in a QTemporaryDir per row; no network.

#include "UpdaterWinPlaceTests.h"

#include <memory>

#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <quazip/quazip.h>
#include <quazip/quazipfile.h>
#include <quazip/quazipnewinfo.h>

#include "updater/UpdaterWinPlace.h"

QTEST_GUILESS_MAIN(UpdaterWinPlaceTests)

using namespace UpdaterWinPlace;

namespace {

const QString NUPKG = QStringLiteral("Darkride-1.1.504-full.nupkg");
const QString PACK_ID = QStringLiteral("Darkride");
const QString RELEASES = QStringLiteral("releases.win.json");
const QString PACKAGE = QStringLiteral("1.1.504");

std::unique_ptr<QTemporaryDir> g_dir;

QString path(const QString& name) {
    return QDir(g_dir->path()).filePath(name);
}

QByteArray sha256(const QByteArray& data) {
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256);
}

bool writeFile(const QString& file, const QByteArray& data) {
    QFile f(file);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}

QByteArray readFile(const QString& file) {
    QFile f(file);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

// extra: more lines inside <metadata> (the runtime rows)
QByteArray nuspec(const QString& version, const QByteArray& extra = QByteArray()) {
    return "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
           "<package xmlns=\"http://schemas.microsoft.com/packaging/2010/07/nuspec.xsd\">\n"
           "  <metadata>\n    <id>Darkride</id>\n    <version>" + version.toUtf8() + "</version>\n"
           "    <title>Darkride</title>\n" + extra + "  </metadata>\n</package>\n";
}

// A zip with the named entries.
bool makeZip(const QString& file, const QList<QPair<QString, QByteArray>>& entries) {
    QuaZip zip(file);
    if (!zip.open(QuaZip::mdCreate)) {
        return false;
    }
    for (const auto& entry : entries) {
        QuaZipFile out(&zip);
        if (!out.open(QIODevice::WriteOnly, QuaZipNewInfo(entry.first)) || out.write(entry.second) != entry.second.size()) {
            return false;
        }
        out.close();
    }
    zip.close();
    return zip.getZipError() == 0;
}

QJsonObject asset(const QString& fileName, const QString& version, qint64 size, const QByteArray& hash) {
    return QJsonObject{ { "PackageId", "Darkride" }, { "Version", version }, { "Type", "Full" },
                        { "FileName", fileName }, { "SHA1", QString(40, QLatin1Char('0')) },
                        { "SHA256", QString::fromLatin1(hash.toHex()) }, { "Size", double(size) },
                        { "NotesMarkdown", "" }, { "NotesHtml", "" } };
}

QByteArray listOf(const QJsonArray& assets) {
    return QJsonDocument(QJsonObject{ { "Assets", assets } }).toJson(QJsonDocument::Compact);
}

// The folder as UpdaterFetch leaves it after both downloads: the package and its list. Returns the signed Result.
UpdaterFeed::Result stagedFolder(const QString& manifestVersion = PACKAGE, const QByteArray& extra = QByteArray()) {
    makeZip(path(NUPKG), { { "Darkride.nuspec", nuspec(manifestVersion, extra) }, { "lib/app/Darkride.exe", "MZ..." } });
    const QByteArray nupkg = readFile(path(NUPKG));
    const QByteArray list = listOf(QJsonArray{ asset(NUPKG, PACKAGE, nupkg.size(), sha256(nupkg)) });
    writeFile(path(RELEASES), list);
    UpdaterFeed::Result r;
    r.verdict = UpdaterFeed::Verdict::Update;
    r.version = QStringLiteral("1.1.5.4");
    r.package = PACKAGE;
    r.files = { { NUPKG, nupkg.size(), sha256(nupkg) }, { RELEASES, list.size(), sha256(list) } };
    return r;
}

} // namespace

void UpdaterWinPlaceTests::init() {
    g_dir = std::make_unique<QTemporaryDir>();
    QVERIFY(g_dir->isValid());
}

void UpdaterWinPlaceTests::cleanup() {
    g_dir.reset();
}

void UpdaterWinPlaceTests::testReleasesList() {
    const QByteArray hash = sha256("the package");
    const qint64 size = 212345678;
    QString why;
    QVERIFY(releasesListMatches(listOf(QJsonArray{ asset(NUPKG, PACKAGE, size, hash) }), NUPKG, PACKAGE, size, hash, &why));
    QJsonObject upper = asset(NUPKG, PACKAGE, size, hash);
    upper.insert("SHA256", QString::fromLatin1(hash.toHex().toUpper()));
    QVERIFY(releasesListMatches(listOf(QJsonArray{ upper }), NUPKG, PACKAGE, size, hash, &why));   // hex in any case

    const QList<QPair<const char*, QByteArray>> refused{
        { "not JSON", "{\"Assets\": [" },
        { "no Assets", QJsonDocument(QJsonObject{ { "assets", QJsonArray{} } }).toJson() },
        { "none", listOf(QJsonArray{}) },
        { "two", listOf(QJsonArray{ asset(NUPKG, PACKAGE, size, hash), asset(NUPKG, PACKAGE, size, hash) }) },
        { "a path in the name", listOf(QJsonArray{ asset("..\\" + NUPKG, PACKAGE, size, hash) }) },
        { "another name", listOf(QJsonArray{ asset("Darkride-1.1.504-delta.nupkg", PACKAGE, size, hash) }) },
        { "another version", listOf(QJsonArray{ asset(NUPKG, "1.1.505", size, hash) }) },
        { "another size", listOf(QJsonArray{ asset(NUPKG, PACKAGE, size + 1, hash) }) },
        { "another hash", listOf(QJsonArray{ asset(NUPKG, PACKAGE, size, sha256("another")) }) },
    };
    for (const auto& row : refused) {
        QVERIFY2(!releasesListMatches(row.second, NUPKG, PACKAGE, size, hash, &why), row.first);
    }
    QJsonObject delta = asset(NUPKG, PACKAGE, size, hash);
    delta.insert("Type", "Delta");
    QVERIFY(!releasesListMatches(listOf(QJsonArray{ delta }), NUPKG, PACKAGE, size, hash, &why));
    QJsonObject textSize = asset(NUPKG, PACKAGE, size, hash);
    textSize.insert("Size", QString::number(size));
    QVERIFY(!releasesListMatches(listOf(QJsonArray{ textSize }), NUPKG, PACKAGE, size, hash, &why));
    QJsonObject badHex = asset(NUPKG, PACKAGE, size, hash);
    badHex.insert("SHA256", "zz");
    QVERIFY(!releasesListMatches(listOf(QJsonArray{ badHex }), NUPKG, PACKAGE, size, hash, &why));
    // sizes no qint64 holds, and a fraction: refused as another size, compared as doubles (code read 1, item 7)
    for (const double odd : { 1e30, -1e30, double(size) + 0.5 }) {
        QJsonObject oddSize = asset(NUPKG, PACKAGE, size, hash);
        oddSize.insert("Size", odd);
        QVERIFY(!releasesListMatches(listOf(QJsonArray{ oddSize }), NUPKG, PACKAGE, size, hash, &why));
        QCOMPARE(why, QStringLiteral("releases list: another size"));
    }
}

void UpdaterWinPlaceTests::testInstallPlace() {
    QVERIFY(QDir(g_dir->path()).mkpath("app/current"));
    QVERIFY(writeFile(path("app/current/Darkride.exe"), "MZ"));
    const QString exe = path("app/current/Darkride.exe");
    // no Update.exe beside current: not an install
    QCOMPARE(findInstallPlace(exe).place, Place::NotInstalled);
    QVERIFY(writeFile(path("app/Update.exe"), "MZ"));
    const InstallPlace good = findInstallPlace(exe);
    QCOMPARE(good.place, Place::CanUpdate);
    QCOMPARE(QDir(good.root).canonicalPath(), QDir(path("app")).canonicalPath());
    QVERIFY(QDir(path("app")).entryList(QDir::Files).contains("Update.exe"));
    QCOMPARE(QDir(path("app")).entryList(QDir::Files).size(), 1);   // the write probe is gone
    // the program not in a folder called current
    QVERIFY(QDir(g_dir->path()).mkpath("app/other"));
    QVERIFY(writeFile(path("app/other/Darkride.exe"), "MZ"));
    QCOMPARE(findInstallPlace(path("app/other/Darkride.exe")).place, Place::NotInstalled);
    // Update.exe as a link is not Velopack's
    QVERIFY(QDir(g_dir->path()).mkpath("linked/current"));
    QVERIFY(writeFile(path("linked/current/Darkride.exe"), "MZ"));
#ifdef Q_OS_WIN
    QVERIFY(QFile::link(path("app/Update.exe"), path("linked/Update.exe.lnk")));
#else
    QVERIFY(QFile::link(path("app/Update.exe"), path("linked/Update.exe")));
    QCOMPARE(findInstallPlace(path("linked/current/Darkride.exe")).place, Place::NotInstalled);
    // a folder this account can't write: the layout is right, the kind is NoWriteAccess (#514's)
    QFile::setPermissions(path("app"), QFileDevice::ReadOwner | QFileDevice::ExeOwner);
    const InstallPlace locked = findInstallPlace(exe);
    QFile::setPermissions(path("app"), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    QCOMPARE(locked.place, Place::NoWriteAccess);
#endif
}

void UpdaterWinPlaceTests::testStageGood() {
    const UpdaterFeed::Result r = stagedFolder();
    const Staged s = stage(g_dir->path(), r);
    QVERIFY2(s.ok, qPrintable(s.why));
}

void UpdaterWinPlaceTests::testStageRefusals() {
    {   // the manifest says another version than the signed one
        const UpdaterFeed::Result r = stagedFolder(QStringLiteral("1.1.505"));
        const Staged s = stage(g_dir->path(), r);
        QVERIFY(!s.ok);
        QCOMPARE(s.why, QStringLiteral("package: its own version isn't the signed one"));
    }
    {   // a third file
        const UpdaterFeed::Result r = stagedFolder();
        QVERIFY(writeFile(path("Darkride-1.1.503-delta.nupkg"), "PK"));
        const Staged s = stage(g_dir->path(), r);
        QVERIFY(!s.ok);
        QCOMPARE(s.why, QStringLiteral("folder: not exactly the two files"));
        QFile::remove(path("Darkride-1.1.503-delta.nupkg"));
    }
    {   // a folder inside
        const UpdaterFeed::Result r = stagedFolder();
        QVERIFY(QDir(g_dir->path()).mkdir("sub"));
        const Staged s = stage(g_dir->path(), r);
        QVERIFY(!s.ok);
        QCOMPARE(s.why, QStringLiteral("folder: something that isn't a plain file"));
        QVERIFY(QDir(g_dir->path()).rmdir("sub"));
    }
    {   // two manifests, or one only in a subfolder
        makeZip(path(NUPKG), { { "a.nuspec", nuspec(PACKAGE) }, { "b.nuspec", nuspec(PACKAGE) } });
        UpdaterFeed::Result r = stagedFolder();
        makeZip(path(NUPKG), { { "a.nuspec", nuspec(PACKAGE) }, { "b.nuspec", nuspec(PACKAGE) } });
        const QByteArray nupkg = readFile(path(NUPKG));
        const QByteArray list = listOf(QJsonArray{ asset(NUPKG, PACKAGE, nupkg.size(), sha256(nupkg)) });
        QVERIFY(writeFile(path(RELEASES), list));
        r.files = { { NUPKG, nupkg.size(), sha256(nupkg) }, { RELEASES, list.size(), sha256(list) } };
        Staged s = stage(g_dir->path(), r);
        QVERIFY(!s.ok);
        QCOMPARE(s.why, QStringLiteral("package: not exactly one manifest"));

        QVERIFY(QFile::remove(path(NUPKG)));
        makeZip(path(NUPKG), { { "lib/Darkride.nuspec", nuspec(PACKAGE) } });
        const QByteArray nupkg2 = readFile(path(NUPKG));
        const QByteArray list2 = listOf(QJsonArray{ asset(NUPKG, PACKAGE, nupkg2.size(), sha256(nupkg2)) });
        QVERIFY(writeFile(path(RELEASES), list2));
        r.files = { { NUPKG, nupkg2.size(), sha256(nupkg2) }, { RELEASES, list2.size(), sha256(list2) } };
        s = stage(g_dir->path(), r);
        QVERIFY(!s.ok);
        QCOMPARE(s.why, QStringLiteral("package: not exactly one manifest"));
    }
    {   // not a zip
        UpdaterFeed::Result r = stagedFolder();
        const QByteArray junk(4096, 'x');
        QVERIFY(writeFile(path(NUPKG), junk));
        const QByteArray list = listOf(QJsonArray{ asset(NUPKG, PACKAGE, junk.size(), sha256(junk)) });
        QVERIFY(writeFile(path(RELEASES), list));
        r.files = { { NUPKG, junk.size(), sha256(junk) }, { RELEASES, list.size(), sha256(list) } };
        const Staged s = stage(g_dir->path(), r);
        QVERIFY(!s.ok);
        QCOMPARE(s.why, QStringLiteral("package: not a zip"));
    }
    {   // the list names another version
        UpdaterFeed::Result r = stagedFolder();
        const QByteArray nupkg = readFile(path(NUPKG));
        const QByteArray list = listOf(QJsonArray{ asset(NUPKG, "1.1.505", nupkg.size(), sha256(nupkg)) });
        QVERIFY(writeFile(path(RELEASES), list));
        r.files[1] = { RELEASES, list.size(), sha256(list) };
        const Staged s = stage(g_dir->path(), r);
        QVERIFY(!s.ok);
        QCOMPARE(s.why, QStringLiteral("releases list: another version"));
    }
}

// a package that names runtimes to install first is refused: Update.exe would download and run their installers
// itself, unchecked (security's read 2, Q4); an empty list is fine
void UpdaterWinPlaceTests::testStageRuntimes() {
    {   // the control: an empty list, and a self-closed one
        UpdaterFeed::Result r = stagedFolder(PACKAGE, "    <runtimeDependencies></runtimeDependencies>\n");
        Staged s = stage(g_dir->path(), r);
        QVERIFY2(s.ok, qPrintable(s.why));
        r = stagedFolder(PACKAGE, "    <runtimeDependencies />\n");
        s = stage(g_dir->path(), r);
        QVERIFY2(s.ok, qPrintable(s.why));
    }
    {   // a runtime named
        const UpdaterFeed::Result r = stagedFolder(PACKAGE, "    <runtimeDependencies>vcredist143-x64</runtimeDependencies>\n");
        const Staged s = stage(g_dir->path(), r);
        QVERIFY(!s.ok);
        QCOMPARE(s.why, QStringLiteral("package: it names runtimes to install first"));
    }
    {   // in another case, inside a child element
        const UpdaterFeed::Result r =
            stagedFolder(PACKAGE, "    <RuntimeDependencies><x>net8-x64-desktop</x></RuntimeDependencies>\n");
        const Staged s = stage(g_dir->path(), r);
        QVERIFY(!s.ok);
        QCOMPARE(s.why, QStringLiteral("package: it names runtimes to install first"));
    }
}

// the hand-over's re-hash (security's M5; code read 1, item 4): each staged file as checked, or which one changed
void UpdaterWinPlaceTests::testStagedFilesUnchanged() {
    const UpdaterFeed::Result r = stagedFolder();
    QString why;
    QVERIFY2(stagedFilesUnchanged(g_dir->path(), r, &why), qPrintable(why));
    QCOMPARE(why, QStringLiteral("unchanged"));
    const QByteArray nupkg = readFile(path(NUPKG));
    QByteArray changed = nupkg;
    changed[changed.size() - 1] = char(changed.at(changed.size() - 1) ^ 0x01);   // one bit, the same size
    QVERIFY(writeFile(path(NUPKG), changed));
    QVERIFY(!stagedFilesUnchanged(g_dir->path(), r, &why));
    QCOMPARE(why, QStringLiteral("the staged package changed since it was checked"));
    QVERIFY(writeFile(path(NUPKG), nupkg));
    QVERIFY(writeFile(path(RELEASES), readFile(path(RELEASES)) + " "));
    QVERIFY(!stagedFilesUnchanged(g_dir->path(), r, &why));
    QCOMPARE(why, QStringLiteral("the staged releases list changed since it was checked"));
    QVERIFY(QFile::remove(path(RELEASES)));
    QVERIFY(!stagedFilesUnchanged(g_dir->path(), r, &why));   // gone
    QCOMPARE(why, QStringLiteral("the staged releases list changed since it was checked"));
}

void UpdaterWinPlaceTests::testClearFolderKeepsWhatLinksName() {
    QTemporaryDir outside;
    QVERIFY(outside.isValid());
    const QString kept = QDir(outside.path()).filePath("keep.txt");
    QVERIFY(writeFile(kept, "not the updater's"));
    QVERIFY(writeFile(path("a.part"), "x"));
    QVERIFY(writeFile(path(NUPKG), "y"));
#ifdef Q_OS_WIN
    QVERIFY(QFile::link(kept, path("link.lnk")));
#else
    QVERIFY(QFile::link(kept, path("link.txt")));
#endif
    QVERIFY(QDir(g_dir->path()).mkdir("sub"));
    clearFolder(g_dir->path());
    QCOMPARE(QDir(g_dir->path()).entryList(QDir::Files | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot), QStringList());
    QVERIFY(QDir(g_dir->path()).exists("sub"));   // folders are never walked into
    QCOMPARE(readFile(kept), QByteArray("not the updater's"));   // a link is removed, never what it names
}

// the hand-over's checks that run off Windows, in their order (nothing is ever started here); on Windows, any folder but
// the private one is refused before a file is hashed (code read 1, item 6)
void UpdaterWinPlaceTests::testPrepareHandOverChecks() {
    QTemporaryDir install;
    QVERIFY(install.isValid());
    const UpdaterFeed::Result r = stagedFolder();
    QString why;
    // the build's package id names the private folder: one that isn't 1-32 letters and digits stops it first
    for (const QString& id : { QString(), QStringLiteral("..\\Darkride"), QStringLiteral("Darkride/updates") }) {
        QCOMPARE(prepareHandOver(install.path(), g_dir->path(), id, r, false, &why), HandOver::NotStarted);
        QCOMPARE(why, QStringLiteral("no package id"));
    }
    QCOMPARE(prepareHandOver(QString(), g_dir->path(), PACK_ID, r, false, &why), HandOver::NotStarted);
    QCOMPARE(why, QStringLiteral("nothing staged"));
    QCOMPARE(prepareHandOver(install.path(), g_dir->path(), PACK_ID, UpdaterFeed::Result(), false, &why),
             HandOver::NotStarted);
    QCOMPARE(why, QStringLiteral("nothing staged"));
    QVERIFY(rootWritable(install.path()));
    QCOMPARE(QDir(install.path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot),
             QStringList());   // the probe is gone
    QString none = QStringLiteral("x");
    QCOMPARE(prepareHandOver(install.path(), g_dir->path(), PACK_ID, r, false, &why), HandOver::NotStarted);
    QCOMPARE(why, QStringLiteral("the installer (Update.exe) isn't in the install folder"));
    QVERIFY(writeFile(QDir(install.path()).filePath("Update.exe"), "MZ"));
#ifdef Q_OS_WIN
    QCOMPARE(prepareHandOver(install.path(), g_dir->path(), PACK_ID, r, false, &why), HandOver::FilesChanged);
    QCOMPARE(why, QStringLiteral("folder: not the private folder"));
#else
    QCOMPARE(prepareHandOver(install.path(), g_dir->path(), PACK_ID, r, true, &why), HandOver::NotStarted);
    QCOMPARE(why, QStringLiteral("Windows only"));   // every check passed
    // a staged file changed
    const QByteArray nupkg = readFile(path(NUPKG));
    QByteArray changed = nupkg;
    changed[0] = char(changed.at(0) ^ 0x01);
    QVERIFY(writeFile(path(NUPKG), changed));
    QCOMPARE(prepareHandOver(install.path(), g_dir->path(), PACK_ID, r, false, &why), HandOver::FilesChanged);
    QCOMPARE(why, QStringLiteral("the staged package changed since it was checked"));
    // the install folder no longer writable: refused before the files are looked at
    QFile::setPermissions(install.path(), QFileDevice::ReadOwner | QFileDevice::ExeOwner);
    const bool writable = rootWritable(install.path());
    const HandOver locked = prepareHandOver(install.path(), g_dir->path(), PACK_ID, r, false, &why);
    QFile::setPermissions(install.path(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    QVERIFY(!writable);
    QCOMPARE(locked, HandOver::CannotWriteHere);
    QCOMPARE(why, QStringLiteral("this account can't write the install folder any more"));
#endif
    QVERIFY(!startPreparedHandOver(&none));   // nothing was prepared
    QVERIFY(none.isEmpty());
}
