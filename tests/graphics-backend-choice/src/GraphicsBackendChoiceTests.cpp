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
