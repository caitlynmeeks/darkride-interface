//
//  VulkanStartMarkTests.cpp
//  tests/vulkan-start-mark/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//

#include "VulkanStartMarkTests.h"

#include <algorithm>

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QProcess>
#include <QtCore/QSettings>
#include <QtCore/QTemporaryDir>
#include <QtCore/QThread>

#include <BuildInfo.h>
#include <DependencyManager.h>
#include <SettingHandle.h>
#include <SettingInterface.h>
#include <SettingKey.h>
#include <SettingManager.h>

#include <graphics/VulkanSetting.h>
#include <graphics/VulkanStartMark.h>
#include <scripting/SettingsScriptingInterface.h>

#if !defined(Q_OS_WIN)
#include <unistd.h>
#endif

namespace {

// The key as VulkanStartMark.cpp stores it; testTheMarkIsInTheFileWhenTheWriteReturns proves it is the one written.
const QString MARK_KEY = QStringLiteral("private/graphicsVulkanStartMark");

// the child of testWhetherTheWriterStillRuns: this same program, started with this name set, only waits
const char* const CHILD_VARIABLE = "DARKRIDE_START_MARK_TEST_CHILD";

// What main() did before the application object existed, for the first row.
struct BeforeTheApplication {
    bool walled { false };
    bool managerOnThisThread { false };
    bool written { false };
    bool inTheFile { false };
    QString file;
};
BeforeTheApplication before;

QString storedMark() {
    return Setting::Handle<QString>(MARK_KEY, QString()).get();
}

void storeMark(const QString& text) {
    Setting::Handle<QString>(MARK_KEY, QString()).set(text);
}

QByteArray fileBytes() {
    QFile file(QSettings().fileName());
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool saveNow() {
    auto manager = DependencyManager::get<Setting::Manager>();
    return manager && QMetaObject::invokeMethod(manager.data(), "saveAll", manager->thread() == QThread::currentThread()
                                                                             ? Qt::DirectConnection : Qt::BlockingQueuedConnection);
}

void spellings() {
    QTest::addColumn<QString>("key");
    QTest::newRow("as stored") << QStringLiteral("private/graphicsVulkanStartMark");
    QTest::newRow("another case") << QStringLiteral("PRIVATE/GraphicsVulkanStartMark");
    QTest::newRow("backslashes and extra slashes") << QStringLiteral("\\private\\\\graphicsVulkanStartMark/");
}

}   // namespace

// The test's own main(): the settings are set up and ONE mark is written BEFORE the application object exists, the
// way the app's start will write its first one (the settings' writer then lives on the main thread and the save
// runs in line). The settings go to a temporary folder of the test's own, under names that are not the app's; if
// that cannot be shown, nothing is written and every row is skipped.
int main(int argc, char** argv) {
    if (qEnvironmentVariableIsSet(CHILD_VARIABLE)) {
        QThread::sleep(60);   // the parent ends it long before
        return 0;
    }
    QTemporaryDir settingsFolder;
    if (settingsFolder.isValid()) {
        QCoreApplication::setOrganizationName(QStringLiteral("DarkrideTests"));
        QCoreApplication::setApplicationName(QStringLiteral("vulkan-start-mark-tests"));
        qunsetenv("XDG_CONFIG_HOME");
        qputenv("TIVOLI_APP_DATA_DIR", settingsFolder.path().toLocal8Bit());
        Setting::init();
        before.file = QSettings().fileName();
        before.walled = before.file.startsWith(settingsFolder.path());
        if (before.walled) {
            auto manager = DependencyManager::get<Setting::Manager>();
            before.managerOnThisThread = manager && manager->thread() == QThread::currentThread();
            before.written = graphics::writeStartMark(graphics::StartStage::Probe);
            before.inTheFile = fileBytes().contains("|probe|");
        }
    }
    QCoreApplication application(argc, argv);
    VulkanStartMarkTests tests;
    return QTest::qExec(&tests, argc, argv);
}

void VulkanStartMarkTests::initTestCase() {
    QVERIFY2(before.walled, qPrintable(QStringLiteral("the settings file is outside the test's folder: ") + before.file));
}

void VulkanStartMarkTests::init() {
    if (!before.walled) {
        QSKIP("the settings are not in the test's own folder");
    }
    graphics::clearStartMark(true);
    QVERIFY(storedMark().isEmpty());
}

// M3, first half. Runs first: it reads what main() found, before init()'s clear could matter (the values are kept).
void VulkanStartMarkTests::testWrittenBeforeTheApplicationObject() {
    QVERIFY2(before.managerOnThisThread, "the settings' writer was not on the main thread before the application object");
    QVERIFY(before.written);
    QVERIFY(before.inTheFile);
}

// M1 (the file's own bytes, not a handle's memory) and M3's second half (the writer on its own thread by now).
void VulkanStartMarkTests::testTheMarkIsInTheFileWhenTheWriteReturns() {
    auto manager = DependencyManager::get<Setting::Manager>();
    QVERIFY(manager);
    QVERIFY2(manager->thread() != QThread::currentThread(), "the settings' writer is expected on its own thread here");
    QVERIFY(!fileBytes().contains("|view|"));           // control: not there before the write

    QVERIFY(graphics::writeStartMark(graphics::StartStage::View));
    const QString stored = storedMark();
    QVERIFY(stored.contains(QStringLiteral("|view|")));   // the key named above is the one the writer stores
    QVERIFY2(fileBytes().contains(stored.toLatin1()), fileBytes().constData());

    const graphics::StartMark mark = graphics::readStartMark();
    QVERIFY(mark.found);
    QCOMPARE(mark.stage, QStringLiteral("view"));
    // this build's version, or "unknown" where the build's version text is not plain letters, digits and . _ + -
    QVERIFY2(mark.version == BuildInfo::VERSION || mark.version == QStringLiteral("unknown"), qPrintable(mark.version));
    QCOMPARE(mark.processId, (qint64)QCoreApplication::applicationPid());
    QVERIFY(qAbs(mark.time - QDateTime::currentSecsSinceEpoch()) <= 5);
}

void VulkanStartMarkTests::testEachStageWritesItsWord() {
    QCOMPARE(QString::fromLatin1(graphics::startStageWord(graphics::StartStage::Probe)), QStringLiteral("probe"));
    QCOMPARE(QString::fromLatin1(graphics::startStageWord(graphics::StartStage::View)), QStringLiteral("view"));
    QCOMPARE(QString::fromLatin1(graphics::startStageWord(graphics::StartStage::Frame)), QStringLiteral("frame"));
    QVERIFY(graphics::writeStartMark(graphics::StartStage::Frame));
    QCOMPARE(graphics::readStartMark().stage, QStringLiteral("frame"));
    QVERIFY(fileBytes().contains("|frame|"));
    QVERIFY(!fileBytes().contains("|view|"));           // one mark: the newer stage replaced the older
}

// M2: a settings folder that cannot be written. The write says false, and no mark reaches the file later either.
void VulkanStartMarkTests::testAWriteThatCannotReachTheDiskSaysSo() {
#if defined(Q_OS_WIN)
    QSKIP("a folder's read-only flag does not stop a file being made in it on Windows");
#else
    if (geteuid() == 0) {
        QSKIP("root writes into a read-only folder");
    }
    const QString file = QSettings().fileName();
    const QString folder = QFileInfo(file).absolutePath();
    const QFile::Permissions folderWas = QFile::permissions(folder);
    const QFile::Permissions fileWas = QFile::permissions(file);
    QVERIFY(graphics::writeStartMark(graphics::StartStage::Probe));     // control: writable, true
    graphics::clearStartMark(true);
    QVERIFY(!fileBytes().contains("|probe|"));

    QVERIFY(QFile::setPermissions(file, QFile::ReadOwner));
    QVERIFY(QFile::setPermissions(folder, QFile::ReadOwner | QFile::ExeOwner));
    const bool written = graphics::writeStartMark(graphics::StartStage::Probe);
    const bool inTheFile = fileBytes().contains("|probe|");
    const QString keptInMemory = storedMark();
    QVERIFY(QFile::setPermissions(folder, folderWas));
    QVERIFY(QFile::setPermissions(file, fileWas));

    QVERIFY(!written);
    QVERIFY(!inTheFile);
    QVERIFY(keptInMemory.isEmpty());            // taken back
    QVERIFY(!graphics::readStartMark().found);
    QVERIFY(saveNow());                         // the folder is writable again: the next write of the settings
    QVERIFY(!fileBytes().contains("|probe|"));  // carries no mark of the start that never tried
#endif
}

// A LATER STAGE'S WRITE THAT FAILS KEEPS THE EARLIER STAGE'S MARK: in memory at once, and in the file after the
// settings' next write (the disk writable again). Otherwise that next write would erase the mark while the start
// it guards is still under way, and a hang after it would leave nothing for the next start to see.
void VulkanStartMarkTests::testAFailedLaterWriteKeepsTheEarlierMark() {
#if defined(Q_OS_WIN)
    QSKIP("a folder's read-only flag does not stop a file being made in it on Windows");
#else
    if (geteuid() == 0) {
        QSKIP("root writes into a read-only folder");
    }
    const QString file = QSettings().fileName();
    const QString folder = QFileInfo(file).absolutePath();
    const QFile::Permissions folderWas = QFile::permissions(folder);
    const QFile::Permissions fileWas = QFile::permissions(file);
    QVERIFY(graphics::writeStartMark(graphics::StartStage::View));      // the earlier stage's mark, on disk
    const QString earlier = storedMark();
    QVERIFY(earlier.contains(QStringLiteral("|view|")));
    QVERIFY(fileBytes().contains("|view|"));

    QVERIFY(QFile::setPermissions(file, QFile::ReadOwner));
    QVERIFY(QFile::setPermissions(folder, QFile::ReadOwner | QFile::ExeOwner));
    const bool written = graphics::writeStartMark(graphics::StartStage::Frame);
    const QString keptInMemory = storedMark();
    const QByteArray fileWhileReadOnly = fileBytes();
    QVERIFY(QFile::setPermissions(folder, folderWas));
    QVERIFY(QFile::setPermissions(file, fileWas));

    QVERIFY(!written);
    QCOMPARE(keptInMemory, earlier);                     // put back: the earlier text exactly, not empty
    QVERIFY(fileWhileReadOnly.contains("|view|"));       // the file never changed
    QVERIFY(!fileWhileReadOnly.contains("|frame|"));
    QVERIFY(graphics::readStartMark().found);
    QCOMPARE(graphics::readStartMark().stage, QStringLiteral("view"));
    QVERIFY(saveNow());                                  // the disk is writable again: the settings' next write
    QVERIFY(fileBytes().contains("|view|"));             // keeps the earlier mark in the file
    QVERIFY(!fileBytes().contains("|frame|"));
    QCOMPARE(storedMark(), earlier);
#endif
}

// The launch that goes on with OpenGL after the view's mark could not be saved (the app's afterViewCouldNotStart(true),
// graphics/GraphicsBackendChoice.cpp): the probe's mark is on disk and, by the row above, back in memory; the app
// stores the mark empty, unwaited. When the settings can be written again the file holds no mark and the tick as
// it was: the next start finds nothing to say and unticks nothing.
void VulkanStartMarkTests::testAfterAFailedViewWriteTheClearLeavesNoMarkAndTheTick() {
#if defined(Q_OS_WIN)
    QSKIP("a folder's read-only flag does not stop a file being made in it on Windows");
#else
    if (geteuid() == 0) {
        QSKIP("root writes into a read-only folder");
    }
    const QByteArray version = BuildInfo::VERSION.toUtf8();
    const QString file = QSettings().fileName();
    const QString folder = QFileInfo(file).absolutePath();
    const QFile::Permissions folderWas = QFile::permissions(folder);
    const QFile::Permissions fileWas = QFile::permissions(file);
    graphics::setVulkanSettingTicked(true);
    QVERIFY(graphics::writeStartMark(graphics::StartStage::Probe));     // its waited save writes the tick too
    const QByteArray atTheProbe = fileBytes();
    QVERIFY(atTheProbe.contains("|probe|"));                            // control: both are in the file
    QVERIFY(atTheProbe.contains("graphicsVulkanTickedForVersion\": \"" + version)
            || atTheProbe.contains("graphicsVulkanTickedForVersion\":\"" + version));

    QVERIFY(QFile::setPermissions(file, QFile::ReadOwner));
    QVERIFY(QFile::setPermissions(folder, QFile::ReadOwner | QFile::ExeOwner));
    const bool written = graphics::writeStartMark(graphics::StartStage::View);
    const QString putBack = storedMark();
    graphics::clearStartMark(false);                                    // what the app does where the launch goes on
    const QString afterTheClear = storedMark();
    const QByteArray fileWhileReadOnly = fileBytes();
    QVERIFY(QFile::setPermissions(folder, folderWas));
    QVERIFY(QFile::setPermissions(file, fileWas));

    QVERIFY(!written);
    QVERIFY(putBack.contains(QStringLiteral("|probe|")));               // control: without the clear the mark would stay
    QVERIFY(afterTheClear.isEmpty());
    QVERIFY(fileWhileReadOnly.contains("|probe|"));                     // the file could not change yet
    QVERIFY(saveNow());                                                 // the disk is writable again
    const QByteArray after = fileBytes();
    QVERIFY(!after.contains("|probe|"));
    QVERIFY(!after.contains("|view|"));
    QVERIFY(!graphics::readStartMark().found);
    QVERIFY(after.contains("graphicsVulkanTickedForVersion\": \"" + version)
            || after.contains("graphicsVulkanTickedForVersion\":\"" + version));
    QVERIFY(graphics::vulkanSettingTicked());
    graphics::untickVulkanSettingAndSave();                             // the next row starts unticked, as this one did
#endif
}

// M4: any stored text is found; each field is checked on its own and nothing is passed on as it was stored.
void VulkanStartMarkTests::testTheReadChecksEveryField_data() {
    QTest::addColumn<QString>("stored");
    QTest::addColumn<bool>("found");
    QTest::addColumn<QString>("version");
    QTest::addColumn<QString>("stage");
    QTest::addColumn<qint64>("time");
    QTest::addColumn<qint64>("processId");
    const QString unknown = QStringLiteral("unknown");
    QTest::newRow("empty") << QString() << false << unknown << unknown << (qint64)0 << (qint64)0;
    QTest::newRow("whole") << QStringLiteral("1.1.5|view|1795000000|4242") << true
        << QStringLiteral("1.1.5") << QStringLiteral("view") << (qint64)1795000000 << (qint64)4242;
    QTest::newRow("an older version's") << QStringLiteral("1.1.4-rc2|probe|1790000000|77") << true
        << QStringLiteral("1.1.4-rc2") << QStringLiteral("probe") << (qint64)1790000000 << (qint64)77;
    QTest::newRow("garbage") << QStringLiteral("not a mark at all") << true << unknown << unknown << (qint64)0 << (qint64)0;
    QTest::newRow("10,000 characters") << QString(10000, QLatin1Char('a')) << true << unknown << unknown << (qint64)0 << (qint64)0;
    QTest::newRow("10,000 characters in a field") << (QString(10000, QLatin1Char('a')) + QStringLiteral("|view|1795000000|4242"))
        << true << unknown << unknown << (qint64)0 << (qint64)0;
    QTest::newRow("HTML in every field") << QStringLiteral("<b>1</b>|<i>view</i>|<u>1</u>|<a href=x>2</a>") << true
        << unknown << unknown << (qint64)0 << (qint64)0;
    QTest::newRow("an img tag for the version") << QStringLiteral("<img src=x>|view|1795000000|4242") << true
        << unknown << QStringLiteral("view") << (qint64)1795000000 << (qint64)4242;
    QTest::newRow("a version too long") << (QString(41, QLatin1Char('1')) + QStringLiteral("|view|1795000000|4242")) << true
        << unknown << QStringLiteral("view") << (qint64)1795000000 << (qint64)4242;
    QTest::newRow("a stage not on the list") << QStringLiteral("1.1.5|swapchain|1795000000|4242") << true
        << QStringLiteral("1.1.5") << unknown << (qint64)1795000000 << (qint64)4242;
    QTest::newRow("a stage in capitals") << QStringLiteral("1.1.5|VIEW|1795000000|4242") << true
        << QStringLiteral("1.1.5") << unknown << (qint64)1795000000 << (qint64)4242;
    QTest::newRow("a time before 2020") << QStringLiteral("1.1.5|view|5|4242") << true
        << QStringLiteral("1.1.5") << QStringLiteral("view") << (qint64)0 << (qint64)4242;
    QTest::newRow("a negative time") << QStringLiteral("1.1.5|view|-1795000000|4242") << true
        << QStringLiteral("1.1.5") << QStringLiteral("view") << (qint64)0 << (qint64)4242;
    QTest::newRow("a time with a space") << QStringLiteral("1.1.5|view| 1795000000|4242") << true
        << QStringLiteral("1.1.5") << QStringLiteral("view") << (qint64)0 << (qint64)4242;
    QTest::newRow("a process id of zero") << QStringLiteral("1.1.5|view|1795000000|0") << true
        << QStringLiteral("1.1.5") << QStringLiteral("view") << (qint64)1795000000 << (qint64)0;
    QTest::newRow("a process id too large") << QStringLiteral("1.1.5|view|1795000000|99999999999") << true
        << QStringLiteral("1.1.5") << QStringLiteral("view") << (qint64)1795000000 << (qint64)0;
    QTest::newRow("three fields") << QStringLiteral("1.1.5|view|1795000000") << true << unknown << unknown << (qint64)0 << (qint64)0;
    QTest::newRow("five fields") << QStringLiteral("1.1.5|view|1795000000|4242|more") << true << unknown << unknown << (qint64)0 << (qint64)0;
}

void VulkanStartMarkTests::testTheReadChecksEveryField() {
    QFETCH(QString, stored);
    QFETCH(bool, found);
    QFETCH(QString, version);
    QFETCH(QString, stage);
    QFETCH(qint64, time);
    QFETCH(qint64, processId);
    storeMark(stored);
    const graphics::StartMark mark = graphics::readStartMark();
    QCOMPARE(mark.found, found);
    QCOMPARE(mark.version, version);
    QCOMPARE(mark.stage, stage);
    QCOMPARE(mark.time, time);
    QCOMPARE(mark.processId, processId);
    // whatever was stored, what comes out is short and plain
    QVERIFY(mark.version.size() <= 40 && mark.stage.size() <= 7);
    QVERIFY(!mark.version.contains(QLatin1Char('<')) && !mark.stage.contains(QLatin1Char('<')));
}

// M5: the script-facing Settings object refuses the key, in three spellings.
void VulkanStartMarkTests::testAScriptCannotWriteTheMark_data() {
    spellings();
}

void VulkanStartMarkTests::testAScriptCannotWriteTheMark() {
    QFETCH(QString, key);
    SettingsScriptingInterface::getInstance()->setValue(key, QStringLiteral("1.1.5|view|1795000000|4242"));
    QVERIFY(storedMark().isEmpty());
    QVERIFY(!graphics::readStartMark().found);
}

// and the settings' own rule names the key protected in the same three spellings: a script's READ of it is refused
// by the same answer (ScriptSettingsInterface asks Setting::isProtected)
void VulkanStartMarkTests::testTheMarkKeyIsProtected_data() {
    spellings();
}

void VulkanStartMarkTests::testTheMarkKeyIsProtected() {
    QFETCH(QString, key);
    QVERIFY(Setting::isProtected(key));
    QVERIFY(!Setting::isProtected(QStringLiteral("graphicsVulkanStartMark")));   // control: outside the private group
}

void VulkanStartMarkTests::testAScriptCannotClearTheMark_data() {
    spellings();
}

void VulkanStartMarkTests::testAScriptCannotClearTheMark() {
    QFETCH(QString, key);
    QVERIFY(graphics::writeStartMark(graphics::StartStage::View));
    const QString written = storedMark();
    SettingsScriptingInterface::getInstance()->setValue(key, QString());
    SettingsScriptingInterface::getInstance()->setValue(key, QStringLiteral("0"));
    QCOMPARE(storedMark(), written);
    QVERIFY(graphics::readStartMark().found);
}

// M6: the waited clear is in the file. Control: without it the mark is still there.
void VulkanStartMarkTests::testTheClearIsInTheFile() {
    QVERIFY(graphics::writeStartMark(graphics::StartStage::Frame));
    QVERIFY(fileBytes().contains("|frame|"));           // control
    graphics::clearStartMark(true);
    QVERIFY(!fileBytes().contains("|frame|"));
    QVERIFY(!graphics::readStartMark().found);
}

// THE PAIR of a fall-back (the app's untickAndClearMarkSaved, graphics/GraphicsBackendChoice.cpp): the mark stored
// empty without a save, then the untick's ONE waited save. Read back from the file's own bytes: neither is left.
void VulkanStartMarkTests::testTheUntickAndTheClearAreOneSavedWrite() {
    const QByteArray version = BuildInfo::VERSION.toUtf8();
    graphics::setVulkanSettingTicked(true);
    QVERIFY(graphics::writeStartMark(graphics::StartStage::View));     // its waited save writes the tick too
    const QByteArray both = fileBytes();
    QVERIFY(both.contains("|view|"));                                  // control: both are in the file
    QVERIFY(both.contains("graphicsVulkanTickedForVersion\": \"" + version) || both.contains("graphicsVulkanTickedForVersion\":\"" + version));

    graphics::clearStartMark(false);
    QVERIFY(fileBytes().contains("|view|"));                           // not saved yet: the file still holds the mark
    graphics::untickVulkanSettingAndSave();
    const QByteArray after = fileBytes();
    QVERIFY(!after.contains("|view|"));
    QVERIFY(!after.contains("graphicsVulkanTickedForVersion\": \"" + version) && !after.contains("graphicsVulkanTickedForVersion\":\"" + version));
    QVERIFY(!graphics::readStartMark().found);
    QVERIFY(!graphics::vulkanSettingTicked());
}

// The unwaited clear: a read finds none at once; the file follows when the settings are next written.
void VulkanStartMarkTests::testTheUnwaitedClearReadsEmptyAtOnce() {
    QVERIFY(graphics::writeStartMark(graphics::StartStage::Frame));
    graphics::clearStartMark(false);
    QVERIFY(!graphics::readStartMark().found);
    QVERIFY(saveNow());
    QVERIFY(!fileBytes().contains("|frame|"));
}

// M9: true only for a live process that is this same program and started no later than the mark's time.
void VulkanStartMarkTests::testWhetherTheWriterStillRuns() {
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    graphics::StartMark mark;
    QVERIFY(!graphics::markWriterStillRuns(mark));      // not found

    mark.found = true;
    mark.time = now;
    mark.processId = 0;
    QVERIFY(!graphics::markWriterStillRuns(mark));      // an unknown id
    mark.processId = 1;
    QVERIFY(!graphics::markWriterStillRuns(mark));      // the system's first process: alive, never ours
    mark.processId = QCoreApplication::applicationPid();
    QVERIFY(!graphics::markWriterStillRuns(mark));      // this process's own id: an old mark, a reused id
#if !defined(Q_OS_WIN)
    mark.processId = getppid();
    QVERIFY(!graphics::markWriterStillRuns(mark));      // alive, and another program (the runner)
#endif
    mark.processId = 0x7ffffff0;
    QVERIFY(!graphics::markWriterStillRuns(mark));      // no such process

    // a child: this same program, only waiting
    QProcess child;
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QString::fromLatin1(CHILD_VARIABLE), QStringLiteral("1"));
    child.setProcessEnvironment(environment);
    child.start(QCoreApplication::applicationFilePath(), QStringList());
    QVERIFY(child.waitForStarted(10000));
    mark.processId = child.processId();
    mark.time = QDateTime::currentSecsSinceEpoch() + 2;   // written after the child started
    const bool runsWithALaterMark = graphics::markWriterStillRuns(mark);
    mark.time = now - 3600;                               // the child started AFTER this mark: not its writer
    const bool runsWithAnEarlierMark = graphics::markWriterStillRuns(mark);
    child.kill();
    QVERIFY(child.waitForFinished(10000));
    mark.time = QDateTime::currentSecsSinceEpoch() + 2;
    const bool runsAfterItEnded = graphics::markWriterStillRuns(mark);

    QVERIFY(runsWithALaterMark);
    QVERIFY(!runsWithAnEarlierMark);
    QVERIFY(!runsAfterItEnded);
}

// M8 (performance): the whole write (store, the waited save, the read back) on a settings file of a real size,
// made here, never a person's own. Each of five calls is printed. PASS (performance's line): the median of the five
// at 20 ms or less AND the slowest at 100 ms or less.
void VulkanStartMarkTests::testTheWriteIsQuickOnALargeSettingsFile() {
    static const int KEYS = 3000;
    static const int CALLS = 5;
    static const qint64 MEDIAN_MOST_MS = 20;
    static const qint64 SLOWEST_MOST_MS = 100;
    const QString value(50, QLatin1Char('v'));
    for (int i = 0; i < KEYS; ++i) {
        Setting::Handle<QString>(QStringLiteral("startMarkTestBulk/key%1").arg(i), QString()).set(value);
    }
    QVERIFY(saveNow());
    const qint64 bytes = QFileInfo(QSettings().fileName()).size();
    QVERIFY2(bytes >= 150 * 1000, qPrintable(QStringLiteral("the made settings file is only %1 bytes").arg(bytes)));

    const graphics::StartStage stages[CALLS] = { graphics::StartStage::Probe, graphics::StartStage::View,
                                                 graphics::StartStage::Frame, graphics::StartStage::Probe,
                                                 graphics::StartStage::View };
    qint64 times[CALLS] = {};
    int call = 0;
    for (const graphics::StartStage stage : stages) {
        QElapsedTimer timer;
        timer.start();
        const bool written = graphics::writeStartMark(stage);
        const qint64 microseconds = timer.nsecsElapsed() / 1000;
        times[call] = microseconds;
        qInfo().noquote() << QStringLiteral("writeStartMark call %1 on a %2 byte settings file: %3 ms")
            .arg(++call).arg(bytes).arg(microseconds / 1000.0, 0, 'f', 2);
        QVERIFY(written);
    }
    std::sort(times, times + CALLS);
    const qint64 median = times[CALLS / 2];
    const qint64 slowest = times[CALLS - 1];
    qInfo().noquote() << QStringLiteral("writeStartMark: the median of %1 calls %2 ms, the slowest %3 ms")
        .arg(CALLS).arg(median / 1000.0, 0, 'f', 2).arg(slowest / 1000.0, 0, 'f', 2);
    QVERIFY2(median <= MEDIAN_MOST_MS * 1000, qPrintable(QStringLiteral("the median call took %1 ms").arg(median / 1000.0, 0, 'f', 2)));
    QVERIFY2(slowest <= SLOWEST_MOST_MS * 1000, qPrintable(QStringLiteral("the slowest call took %1 ms").arg(slowest / 1000.0, 0, 'f', 2)));
}
