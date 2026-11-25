//
//  WebEntityLockTests.cpp
//  tests/web-entity-lock/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//
//  The Web entity renderer (libraries/entities-renderer, RenderableWebEntityItem.cpp) keeps its state under a
//  read-write lock, and its page surface does work on the main thread that can call back into the renderer (the
//  renderer's event handler is asked for from inside the surface's own calls). The lock cannot be taken for reading by
//  the thread that holds it for writing, so no call into the surface may be made with the write lock held if its way
//  back takes the lock. The first row shows the lock's rule; the others read the renderer's source, since a renderer
//  cannot be made here without the app.
//

#include "WebEntityLockTests.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QStringList>
#include <QtTest/QtTest>

#include <shared/ReadWriteLockable.h>

QTEST_GUILESS_MAIN(WebEntityLockTests)

namespace {

const char* const RENDERER = "libraries/entities-renderer/src/RenderableWebEntityItem.cpp";

// a source file of the tree this test was built from (the build folder lies inside it); empty when not found
QByteArray sourceText(const QString& path) {
    QDir root(QCoreApplication::applicationDirPath());
    bool there = false;
    for (int up = 0; up < 10 && !there; ++up) {
        there = root.exists(path) && root.exists("tests/web-entity-lock/src/WebEntityLockTests.cpp");
        if (!there && !root.cdUp()) {
            break;
        }
    }
    QFile file(root.filePath(path));
    return (there && file.open(QIODevice::ReadOnly)) ? file.readAll() : QByteArray();
}

// from `opening` to the first `closing` after it; empty when either is missing
QByteArray between(const QByteArray& text, const char* opening, const char* closing) {
    const int from = text.indexOf(opening);
    if (from < 0) {
        return QByteArray();
    }
    const int to = text.indexOf(closing, from);
    return to < 0 ? QByteArray() : text.mid(from, to - from);
}

}   // namespace

void WebEntityLockTests::testWriteHolderCannotRead() {
    ReadWriteLockable lock;   // the renderer's base: a recursive QReadWriteLock
    bool readInsideWrite = true, readRan = false, writeInsideWrite = false, readInsideRead = false;
    lock.withWriteLock([&] {
        // a try, so that the row ends: a plain read here would wait for this thread's own write lock for good
        readInsideWrite = lock.withTryReadLock([&] { readRan = true; }, 50);
        writeInsideWrite = lock.withTryWriteLock([] {}, 50);
    });
    QVERIFY(!readInsideWrite);
    QVERIFY(!readRan);
    QVERIFY(writeInsideWrite);   // the same kind again is given (the lock is recursive)
    lock.withReadLock([&] {
        readInsideRead = lock.withTryReadLock([] {}, 50);
    });
    QVERIFY(readInsideRead);
    // and with nothing held a read is given at once: the control for the first line
    QVERIFY(lock.withTryReadLock([] {}, 50));
}

void WebEntityLockTests::testResizeOutsideTheLockBySource() {
    const QByteArray text = sourceText(RENDERER);
    QVERIFY2(!text.isEmpty(), "the source tree was not found above the test's folder");
    // the post-update step: from its first line to its last
    const QByteArray step = between(text, "pushPostUpdateLambda(key, [this, entity] {", "\n            });\n");
    QVERIFY(!step.isEmpty());
    const int lockOpens = step.indexOf("withWriteLock([&] {");
    const int lockCloses = step.indexOf("\n                });\n", lockOpens);
    const int resize = step.indexOf("->resize(");
    QVERIFY(lockOpens > 0 && lockCloses > lockOpens && resize > 0);
    // the resize comes after the lock is let go, on a pointer copied under it, and only if there is a surface
    QVERIFY2(resize > lockCloses, "the page surface is resized with the renderer's write lock held");
    QCOMPARE(step.mid(lockOpens, lockCloses - lockOpens).count("resize("), 0);
    QVERIFY(step.mid(lockOpens, lockCloses - lockOpens).contains("webSurface = _webSurface;"));
    QVERIFY(step.mid(lockCloses).contains("if (webSurface) {\n                    webSurface->resize("));
    // and it is the file's one resize of a surface
    QCOMPARE(text.count("->resize("), 1);
}

void WebEntityLockTests::testEventHandlerOnMainBySource() {
    const QByteArray text = sourceText(RENDERER);
    QVERIFY2(!text.isEmpty(), "the source tree was not found above the test's folder");
    const QByteArray body = between(text, "QObject* WebEntityRenderer::getEventHandler() {", "\n}\n");
    QVERIFY(!body.isEmpty());
    const int onMain = body.indexOf("if (QThread::currentThread() == qApp->thread()) {");
    const int answer = body.indexOf("return _webSurface ? _webSurface->getEventHandler() : nullptr;", onMain);
    const int locked = body.indexOf("resultWithReadLock<QObject*>(");
    QVERIFY2(onMain > 0, "the event handler is asked for under the lock on the main thread too");
    // the main thread's answer first, with no lock; every other thread still takes the read lock
    QVERIFY(answer > onMain && locked > answer);
    QCOMPARE(body.left(locked).count("Lock"), 0);
    // what makes that safe: the surface pointer is set and cleared in two functions only (both the main thread's)
    QCOMPARE(text.count("acquireWebSurface(newSourceURL"), 1);
    QCOMPARE(text.count(".swap(_webSurface)"), 1);
    QCOMPARE(text.count("_webSurface = ") + text.count("_webSurface.reset(") + text.count("_webSurface.clear("), 0);
}

void WebEntityLockTests::testSurfaceCallsUnderTheLockBySource() {
    const QByteArray text = sourceText(RENDERER);
    QVERIFY2(!text.isEmpty(), "the source tree was not found above the test's folder");
    // the update's block under the write lock: from its first line to its closing line
    const QByteArray block = between(text, "    withWriteLock([&] {\n        _inputMode = entity->getInputMode();", "\n    });\n");
    QVERIFY(!block.isEmpty());
    QStringList calls;
    const QList<QByteArray> lines = block.split('\n');
    for (const QByteArray& whole : lines) {
        QByteArray line = whole.trimmed();
        const int comment = line.indexOf("//");
        if (comment >= 0) {
            line = line.left(comment).trimmed();
        }
        if (line.contains("_webSurface->") || line.contains("buildWebSurface(")) {
            calls << QString::fromUtf8(line);
        }
    }
    // These still run with the write lock held. Each is safe only because the event handler is answered without the
    // lock on the main thread (the row above) and none has another way back into the renderer that takes the lock.
    // A new line here stops the row: move it out of the lock, or rule it in this list.
    const QStringList known {
        "buildWebSurface(entity, newSourceURL);",
        "if (_webSurface->getRootItem()) {",
        // the failed Web panel's retry (TIVOLI_WEB_PANEL_FAILED_START, the Mac lift chain): a retry's new surface is
        // given the entity's four values once, the same four calls as the lines below, with the renderer's copies
        "_webSurface->getRootItem()->setProperty(\"scriptURL\", _scriptURL);",
        "_webSurface->getRootItem()->setProperty(\"transparentBackground\", false);",
        "_webSurface->getRootItem()->setProperty(\"transparentBackground\", _transparentBackground);",
        "_webSurface->setMaxFps(_maxFPS);",
        "_webSurface->getSurfaceContext()->setContextProperty(\"globalPosition\", vec3toVariant(_contextPosition));",
        "_webSurface->getRootItem()->setProperty(URL_PROPERTY, newSourceURL);",
        "_webSurface->getRootItem()->setProperty(\"scriptURL\", scriptURL);",
        "_webSurface->getRootItem()->setProperty(\"transparentBackground\", false);",
        "_webSurface->getRootItem()->setProperty(\"transparentBackground\", transparentBackground);",
        "_webSurface->setMaxFps(maxFPS);",
        "_webSurface->getSurfaceContext()->setContextProperty(\"globalPosition\", vec3toVariant(contextPosition));" };
    QCOMPARE(calls, known);
}
