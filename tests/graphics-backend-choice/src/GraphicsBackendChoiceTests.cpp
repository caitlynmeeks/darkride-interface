//
//  GraphicsBackendChoiceTests.cpp
//  tests/graphics-backend-choice/src
//
//  Created by rendering (Darkride) on 2026-11-21.
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//
#include "GraphicsBackendChoiceTests.h"

#include <graphics/GraphicsBackendChoice.h>
#include <graphics/QtCardVariable.h>

#include <QtCore/QProcessEnvironment>

QTEST_GUILESS_MAIN(GraphicsBackendChoiceTests)

// The log lines of one call, as the message handler saw them.
namespace {
QStringList lines;
void keepLine(QtMsgType, const QMessageLogContext&, const QString& message) {
    lines << message;
}
QStringList linesOf(const QString& asked) {
    lines.clear();
    const QtMessageHandler before = qInstallMessageHandler(keepLine);
    graphics::chooseBackend(asked);
    qInstallMessageHandler(before);
    return lines;
}
const QString REFUSAL = QStringLiteral("Vulkan isn't part of this build, so Darkride is using its usual graphics (OpenGL).");
}

// The order of the slots matters: the start-up line is one value for the process, and the first two leave it alone.
void GraphicsBackendChoiceTests::testNothingAskedIsOpenGL() {
    QCOMPARE(linesOf(QString()), QStringList());
    QCOMPARE(graphics::backendChoiceLine(), QStringLiteral("Graphics backend: OpenGL"));
}

void GraphicsBackendChoiceTests::testOpenGLAskedIsOpenGL() {
    QCOMPARE(linesOf(QStringLiteral("opengl")), QStringList());
    QCOMPARE(linesOf(QStringLiteral("OpenGL")), QStringList());
    QCOMPARE(graphics::backendChoiceLine(), QStringLiteral("Graphics backend: OpenGL"));
}

void GraphicsBackendChoiceTests::testVulkanAskedIsRefused_data() {
    QTest::addColumn<QString>("asked");
    QTest::newRow("lower case") << QStringLiteral("vulkan");
    QTest::newRow("capital") << QStringLiteral("Vulkan");
    QTest::newRow("upper case") << QStringLiteral("VULKAN");
}

void GraphicsBackendChoiceTests::testVulkanAskedIsRefused() {
    QFETCH(QString, asked);
    const QStringList said = linesOf(asked);
    // the fixed sentence once, then the start-up line; nothing else (no probe ran: it would say what it found)
    QCOMPARE(said.size(), 2);
    QCOMPARE(said.at(0), REFUSAL);
    QCOMPARE(said.at(1), QStringLiteral("Graphics backend: OpenGL (Vulkan asked; not part of this build)"));
    QCOMPARE(graphics::backendChoiceLine(), said.at(1));
    QVERIFY(!graphics::backendChoiceLine().contains(QStringLiteral("probe")));
}

void GraphicsBackendChoiceTests::testAnUnknownNameIsOpenGL() {
    const QStringList said = linesOf(QStringLiteral("metal"));
    QCOMPARE(said.size(), 1);
    QVERIFY(said.at(0).startsWith(QStringLiteral("Graphics backend: OpenGL (the backend asked for is not one this client knows")));
}

// The words kits read by their beginning (team/performance's backend-check.sh): a start that really draws with Vulkan
// begins "Graphics backend: Vulkan, " and never ends in "OpenGL"; every fall-back begins "Graphics backend: Vulkan
// asked, " and ends in "OpenGL"; what was chosen before the start is not a "Graphics backend:" line at all.
void GraphicsBackendChoiceTests::testTheStartUpLinesWords() {
    const QString gpu = QStringLiteral("Some GPU"), driver = QStringLiteral("123, Vulkan 1.2.3"), layers = QStringLiteral("none"),
                  probe = QStringLiteral("4.5"), backend = QStringLiteral("a backend");
    const QString chosen = graphics::lines::chosen(gpu, driver, layers, probe, backend);
    QCOMPARE(chosen, QStringLiteral("Vulkan asked, Some GPU, driver 123, Vulkan 1.2.3, layers none, probe 4.5 ms; backend \"a backend\" chosen for the view"));

    const QString choice = graphics::lines::choice(chosen);
    QVERIFY(choice.startsWith(QStringLiteral("Graphics choice: Vulkan asked, ")));
    QVERIFY(!choice.contains(QStringLiteral("Graphics backend:")));

    const QString started = graphics::lines::started(gpu, driver, layers, probe, backend);
    QCOMPARE(started, QStringLiteral("Graphics backend: Vulkan, Some GPU, driver 123, Vulkan 1.2.3, layers none, probe 4.5 ms; backend \"a backend\" started for the view"));
    QVERIFY(started.startsWith(QStringLiteral("Graphics backend: Vulkan, ")));
    QVERIFY(!started.endsWith(QStringLiteral("OpenGL")));
    QVERIFY(!started.contains(QStringLiteral("Vulkan asked")));

    for (const QString& what : { QStringLiteral("it could not start for the view (at the swapchain: no surface)"),
                                 QStringLiteral("it could not start for the view"),
                                 QStringLiteral("its display plug-ins were asked for before the view's start") }) {
        const QString fellBack = graphics::lines::fellBack(chosen, what);
        QVERIFY(fellBack.startsWith(QStringLiteral("Graphics backend: Vulkan asked, ")));
        QVERIFY(fellBack.endsWith(QStringLiteral(": OpenGL")));
        QVERIFY(fellBack != started);
    }
}

// What a build that can run Vulkan says besides the "Graphics backend:" line. Their words are pinned here (kits read
// "Graphics test shape:" and "Graphics environment:" by their beginning) and none of them is a "Graphics backend:"
// line. This test is a build that CANNOT run Vulkan: it says none of them and removes no variable.
void GraphicsBackendChoiceTests::testTheStartUpNotes() {
    QCOMPARE(graphics::lines::testShape(),
             QStringLiteral("Graphics test shape: this build opens the Vulkan SDK's loader and keeps the VK_ variables "
                            "(DARKRIDE_VULKAN_SDK_LOADER); not a product build, not for timing"));
    QCOMPARE(graphics::lines::environmentCleared(0, -1), QStringLiteral("Graphics environment: 0 VK_ or MVK_ variable(s) removed before the start"));
    QCOMPARE(graphics::lines::environmentCleared(3, 1),
             QStringLiteral("Graphics environment: 3 VK_ or MVK_ variable(s) removed before the start, 1 thread(s) in the process at that moment"));
    QVERIFY(graphics::lines::environmentNotCleared().startsWith(QStringLiteral("Graphics environment: ")));
    QVERIFY(graphics::lines::environmentNotCleared().endsWith(QStringLiteral("Vulkan is not used in this run")));
    for (const QString& line : { graphics::lines::testShape(), graphics::lines::environmentCleared(1, 2), graphics::lines::environmentNotCleared() }) {
        QVERIFY(!line.contains(QStringLiteral("Graphics backend:")));
    }

    // a card asked for by name: a refused text ends on OpenGL in a "Graphics backend:" line; an accepted one is said
    // at the end of the "Graphics choice:" line
    QCOMPARE(graphics::lines::cardTextRefused(),
             QStringLiteral("Graphics backend: Vulkan asked, the graphics card text asked for is not 1 to 64 plain characters; OpenGL"));
    QCOMPARE(graphics::lines::cardAskedFor(QStringLiteral("RTX")), QStringLiteral("; card asked for by name: \"RTX\""));

    QVERIFY(graphics::startUpNotes().isEmpty());
    qputenv("VK_DARKRIDE_TEST_NAME", "kept");
    graphics::clearVulkanEnvironment();
    QCOMPARE(qgetenv("VK_DARKRIDE_TEST_NAME"), QByteArray("kept"));
    qunsetenv("VK_DARKRIDE_TEST_NAME");
}

// Windows' start gives Qt the 3D view's card through one environment variable (graphics/QtCardVariable.h). What the
// launch had for it, nothing or a text, is what stands after the put-back; "no place" writes nothing; a second pin
// keeps the first save. The rows read the process's own environment, which is what a child process is handed.
namespace {
QString handedToAChild(bool& there) {
    const QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    const QString name = QString::fromLatin1(graphics::qtcard::VARIABLE);
    there = environment.contains(name);
    return environment.value(name);
}
}

void GraphicsBackendChoiceTests::testTheCardGivenToQtIsPutBack_data() {
    QTest::addColumn<bool>("launchHadIt");
    QTest::addColumn<QByteArray>("launchText");
    QTest::newRow("the launch had no variable") << false << QByteArray();
    QTest::newRow("the launch had a card of its own") << true << QByteArray("7");
    QTest::newRow("the launch had an empty text") << true << QByteArray("");
    QTest::newRow("the launch had a text that is no number") << true << QByteArray("not a card");
}

void GraphicsBackendChoiceTests::testTheCardGivenToQtIsPutBack() {
    QFETCH(bool, launchHadIt);
    QFETCH(QByteArray, launchText);
    using namespace graphics::qtcard;
    const bool hadBefore = qEnvironmentVariableIsSet(VARIABLE);
    const QByteArray textBefore = qgetenv(VARIABLE);
    if (launchHadIt) {
        qputenv(VARIABLE, launchText);
    } else {
        qunsetenv(VARIABLE);
    }
    // What the launch REALLY has is what the platform kept: on Windows a write of an empty text removes the variable
    // (qputenv's own documentation), so there the "empty text" row is a launch that had none. The rows below hold
    // the code to what was there, whichever it is.
    launchHadIt = qEnvironmentVariableIsSet(VARIABLE);
    launchText = qgetenv(VARIABLE);
#if defined(Q_OS_WIN)
    if (QByteArray(QTest::currentDataTag()) == "the launch had an empty text") {
        QVERIFY(!launchHadIt);
    }
#endif
    bool there = false;

    // no place: refused, nothing saved, nothing written
    QVERIFY(!pin(-1));
    QVERIFY(!pinned());
    QCOMPARE(qEnvironmentVariableIsSet(VARIABLE), launchHadIt);
    QCOMPARE(qgetenv(VARIABLE), launchText);
    // a put-back with no pin standing changes nothing
    putBack();
    QCOMPARE(qEnvironmentVariableIsSet(VARIABLE), launchHadIt);
    QCOMPARE(qgetenv(VARIABLE), launchText);

    // the pin: a child is handed the place
    QVERIFY(pin(1));
    QVERIFY(pinned());
    QCOMPARE(qgetenv(VARIABLE), QByteArray("1"));
    QCOMPARE(handedToAChild(there), QStringLiteral("1"));
    QVERIFY(there);
    // a second pin writes its place and keeps the FIRST save
    QVERIFY(pin(0));
    QCOMPARE(qgetenv(VARIABLE), QByteArray("0"));
    // a refused place while a pin stands leaves the pin as it is
    QVERIFY(!pin(-1));
    QVERIFY(pinned());
    QCOMPARE(qgetenv(VARIABLE), QByteArray("0"));

    // the put-back: what the launch had, and that is what a child is handed
    putBack();
    QVERIFY(!pinned());
    QCOMPARE(qEnvironmentVariableIsSet(VARIABLE), launchHadIt);
    QCOMPARE(qgetenv(VARIABLE), launchText);
    QCOMPARE(handedToAChild(there), QString::fromLatin1(launchText));
    QCOMPARE(there, launchHadIt);
    // a second put-back changes nothing
    putBack();
    QCOMPARE(qEnvironmentVariableIsSet(VARIABLE), launchHadIt);
    QCOMPARE(qgetenv(VARIABLE), launchText);

    if (hadBefore) {
        qputenv(VARIABLE, textBefore);
    } else {
        qunsetenv(VARIABLE);
    }
}
