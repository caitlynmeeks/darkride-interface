//
//  LossInputCutTests.cpp
//  tests/loss-input-cut/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "LossInputCutTests.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QRegularExpression>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtGui/QFileOpenEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QWindow>
#include <QtTest/QtTest>
#include <QtWidgets/QDialog>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QWidget>

#include "graphics/LossInputCut.h"

QTEST_MAIN(LossInputCutTests)

namespace {

// receivers that count what reaches them (an event the filter takes never gets this far)
class CountingWidget : public QWidget {
public:
    using QWidget::QWidget;
    int keys { 0 };
    int presses { 0 };
protected:
    void keyPressEvent(QKeyEvent* event) override { keys++; event->accept(); }
    void mousePressEvent(QMouseEvent* event) override { presses++; event->accept(); }
};

class CountingWindow : public QWindow {
public:
    int keys { 0 };
    int presses { 0 };
protected:
    void keyPressEvent(QKeyEvent* event) override { keys++; event->accept(); }
    void mousePressEvent(QMouseEvent* event) override { presses++; event->accept(); }
};

// neither a widget nor a window (a QShortcut, the app object, a QML item's kind): counts every event by its type
class CountingObject : public QObject {
public:
    QList<int> seen;
    bool event(QEvent* event) override {
        seen << (int)event->type();
        return true;
    }
};

void key(QObject* receiver) {
    QKeyEvent event(QEvent::KeyPress, Qt::Key_A, Qt::NoModifier, "a");
    QCoreApplication::sendEvent(receiver, &event);
}

void press(QObject* receiver) {
    QMouseEvent event(QEvent::MouseButtonPress, QPointF(2, 2), QPointF(2, 2), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(receiver, &event);
}

// a whole click on a button that is not shown: the press and the release, as its own handlers take them
void click(QPushButton* button) {
    const QPointF at(button->rect().center());
    QMouseEvent down(QEvent::MouseButtonPress, at, at, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(button, &down);
    QMouseEvent up(QEvent::MouseButtonRelease, at, at, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(button, &up);
}

// every event type the filter takes (LossInputCut.cpp's list, written out again here on purpose: a type dropped
// from the filter fails its row)
const QList<QEvent::Type> TAKEN {
    QEvent::MouseButtonPress, QEvent::MouseButtonRelease, QEvent::MouseButtonDblClick, QEvent::MouseMove, QEvent::Wheel,
    QEvent::TouchBegin, QEvent::TouchUpdate, QEvent::TouchEnd, QEvent::TouchCancel,
    QEvent::TabletPress, QEvent::TabletMove, QEvent::TabletRelease,
    QEvent::NativeGesture, QEvent::Gesture, QEvent::GestureOverride,
    QEvent::KeyPress, QEvent::KeyRelease, QEvent::ShortcutOverride, QEvent::Shortcut, QEvent::InputMethod,
    QEvent::ContextMenu, QEvent::DragEnter, QEvent::DragMove, QEvent::DragLeave, QEvent::Drop, QEvent::FileOpen };

// event types that must go on arriving: the app still has to run its timers and queued calls, lay out, and close
const QList<QEvent::Type> PASSING {
    QEvent::Timer, QEvent::MetaCall, QEvent::Resize, QEvent::Move, QEvent::Show, QEvent::Hide, QEvent::Close, QEvent::Quit,
    QEvent::FocusIn, QEvent::FocusOut, QEvent::WindowActivate, QEvent::WindowDeactivate, QEvent::UpdateRequest,
    QEvent::LayoutRequest, QEvent::DeferredDelete, QEvent::User };

// a source file of the tree this test was built from (the build folder lies inside it); empty when not found
QByteArray sourceText(const QString& path) {
    QDir root(QCoreApplication::applicationDirPath());
    bool there = false;
    for (int up = 0; up < 10 && !there; ++up) {
        there = root.exists(path) && root.exists("tests/loss-input-cut/src/LossInputCutTests.cpp");
        if (!there && !root.cdUp()) {
            break;
        }
    }
    QFile file(root.filePath(path));
    // read with LF line ends on every platform: a Windows checkout can write CRLF (core.autocrlf), and the rows below
    // search text that holds "\n" (bodyOf's closing brace, a line's end)
    return (there && file.open(QIODevice::ReadOnly)) ? file.readAll().replace("\r\n", "\n") : QByteArray();
}

// from `opening` to the first line that is a lone closing brace: a function's whole text
QByteArray bodyOf(const QByteArray& text, const char* opening) {
    const int from = text.indexOf(opening);
    if (from < 0) {
        return QByteArray();
    }
    const int to = text.indexOf("\n}\n", from);
    return to < 0 ? QByteArray() : text.mid(from, to - from);
}

}   // namespace

void LossInputCutTests::testTheCut() {
    // THE RECEIVERS, none ever shown.
    // (1) the view's kind: a widget that is its own top-level window
    CountingWidget view;
    // (2) a docked panel's kind: a child widget of another top-level window
    QWidget dockWindow;
    CountingWidget inDock(&dockWindow);
    // (3) a QWindow that is no widget (a panel's own window)
    CountingWindow plainWindow;
    // (4) an object that is neither (a shortcut, a QML item, the app object's kind)
    CountingObject object;
    // (5) the closing dialog, (6) a button in it, (7) its own window object
    QDialog dialog;
    QPushButton button("Close", &dialog);
    button.setGeometry(0, 0, 80, 30);
    int clicked = 0;
    connect(&button, &QPushButton::clicked, this, [&]() { clicked++; });
    CountingWidget inDialog(&dialog);
    dialog.winId();   // makes its window object without showing it
    QVERIFY(dialog.windowHandle() != nullptr);

    // BEFORE THE INSTALL (the controls: every row below reads a change from these)
    QVERIFY(!losscut::isOn());
    key(&view); press(&view);
    QCOMPARE(view.keys, 1); QCOMPARE(view.presses, 1);
    key(&inDock); press(&inDock);
    QCOMPARE(inDock.keys, 1); QCOMPARE(inDock.presses, 1);
    key(&plainWindow); press(&plainWindow);
    QCOMPARE(plainWindow.keys, 1); QCOMPARE(plainWindow.presses, 1);
    for (QEvent::Type type : TAKEN) {
        QEvent event(type);
        QCoreApplication::sendEvent(&object, &event);
    }
    QCOMPARE(object.seen.size(), TAKEN.size());   // all 26 arrive while nothing is installed
    click(&button);
    QCOMPARE(clicked, 1);
    // an open-this-address event reaches the app object's own filters before the install (the FileOpen row's control)
    // (a filter of ours installed FIRST, so asked after the cut's: Qt asks the last installed first)
    struct Watcher : QObject {
        int fileOpens { 0 };
        bool eventFilter(QObject*, QEvent* event) override {
            if (event->type() == QEvent::FileOpen) {
                fileOpens++;
                return true;   // taken here, so the app object itself never handles it in this test
            }
            return false;
        }
    } watcher;
    qApp->installEventFilter(&watcher);
    {
        QFileOpenEvent open(QUrl("tivoli://example.invalid/0,0,0"));
        QCoreApplication::sendEvent(qApp, &open);
    }
    QCOMPARE(watcher.fileOpens, 1);

    // no app: nothing is installed, and the one install of the run is not used up
    QVERIFY(!losscut::install(nullptr));
    QVERIFY(!losscut::isOn());

    // THE INSTALL, with no dialog handed over yet: nothing passes, the dialog's own widgets included
    QVERIFY(losscut::install(qApp));
    QVERIFY(losscut::isOn());
    QVERIFY(!losscut::install(qApp));   // a second install does nothing and says so
    key(&view); press(&view);
    QCOMPARE(view.keys, 1); QCOMPARE(view.presses, 1);
    click(&button);
    QCOMPARE(clicked, 1);
    key(&inDialog);
    QCOMPARE(inDialog.keys, 0);

    // THE DIALOG HANDED OVER. Rows 1 to 4: every other receiver's input is taken
    losscut::dialogIs(&dialog);
    key(&view); press(&view);
    QCOMPARE(view.keys, 1); QCOMPARE(view.presses, 1);
    key(&inDock); press(&inDock);
    QCOMPARE(inDock.keys, 1); QCOMPARE(inDock.presses, 1);
    key(&plainWindow); press(&plainWindow);
    QCOMPARE(plainWindow.keys, 1); QCOMPARE(plainWindow.presses, 1);
    object.seen.clear();
    for (QEvent::Type type : TAKEN) {
        QEvent event(type);
        event.ignore();   // a new event starts accepted: the filter's own accept is what the next line reads
        QVERIFY2(QCoreApplication::sendEvent(&object, &event), qPrintable(QString("type %1 was not taken").arg((int)type)));
        QVERIFY2(event.isAccepted(), qPrintable(QString("type %1 was not accepted").arg((int)type)));
    }
    QCOMPARE(object.seen.size(), 0);   // none of the 26 arrives
    // the open-this-address event no longer reaches the app's other filters (red without FileOpen in the list)
    {
        QFileOpenEvent open(QUrl("tivoli://example.invalid/0,0,0"));
        QCoreApplication::sendEvent(qApp, &open);
    }
    QCOMPARE(watcher.fileOpens, 1);
    // everything that is not input goes on arriving
    for (QEvent::Type type : PASSING) {
        QEvent event(type);
        QCoreApplication::sendEvent(&object, &event);
    }
    QCOMPARE(object.seen.size(), PASSING.size());
    int timerFired = 0;
    QTimer::singleShot(0, this, [&]() { timerFired++; });
    QTRY_COMPARE(timerFired, 1);   // a timer and its queued call, through the real event loop

    // Rows 5 to 7: the closing dialog's own input arrives as always
    click(&button);
    QCOMPARE(clicked, 2);   // (6) a widget whose top-level window is the dialog: the button works
    key(&inDialog); press(&inDialog);
    QCOMPARE(inDialog.keys, 1); QCOMPARE(inDialog.presses, 1);
    {
        // (5) the dialog itself and (7) its window object: the filter lets the event go on (sendEvent's answer is
        // then the receiver's own; what the filter decided is read by a second filter of ours on the receiver)
        struct Reached : QObject {
            int keys { 0 };
            bool eventFilter(QObject*, QEvent* event) override {
                if (event->type() == QEvent::KeyPress) {
                    keys++;
                    return true;
                }
                return false;
            }
        } reached;
        dialog.installEventFilter(&reached);
        dialog.windowHandle()->installEventFilter(&reached);
        key(&dialog);
        QCOMPARE(reached.keys, 1);
        key(dialog.windowHandle());
        QCOMPARE(reached.keys, 2);
        // the same second filter on a receiver outside the dialog is never reached (the control for the two above)
        view.installEventFilter(&reached);
        key(&view);
        QCOMPARE(reached.keys, 2);
    }

    // A TOP-LEVEL WINDOW MADE AFTER THE LOSS, and a child of it: taken like the rest
    CountingWidget late;
    CountingWidget inLate(&late);
    key(&late); press(&late); key(&inLate); press(&inLate);
    QCOMPARE(late.keys, 0); QCOMPARE(late.presses, 0); QCOMPARE(inLate.keys, 0); QCOMPARE(inLate.presses, 0);
    // also a second dialog that was NOT handed over, and a button in it
    QDialog other;
    QPushButton otherButton("Other", &other);
    otherButton.setGeometry(0, 0, 80, 30);
    int otherClicked = 0;
    connect(&otherButton, &QPushButton::clicked, this, [&]() { otherClicked++; });
    click(&otherButton);
    QCOMPARE(otherClicked, 0);

    // A SECOND HAND-OVER: the new dialog's button works, the earlier dialog's no longer does
    losscut::dialogIs(&other);
    click(&otherButton);
    QCOMPARE(otherClicked, 1);
    click(&button);
    QCOMPARE(clicked, 2);

    // A DIALOG THAT HAS GONE lets nothing through: not its old widgets' addresses, not anything else
    {
        auto gone = new QDialog();
        auto goneButton = new QPushButton("Gone", gone);
        goneButton->setGeometry(0, 0, 80, 30);
        losscut::dialogIs(gone);
        delete gone;   // its button goes with it
    }
    click(&otherButton);
    QCOMPARE(otherClicked, 1);
    key(&view);
    QCOMPARE(view.keys, 1);
    // and no dialog at all
    losscut::dialogIs(&other);
    click(&otherButton);
    QCOMPARE(otherClicked, 2);
    losscut::dialogIs(nullptr);
    click(&otherButton);
    QCOMPARE(otherClicked, 2);

    QVERIFY(losscut::isOn());   // to the end of the run
    qApp->removeEventFilter(&watcher);
}

void LossInputCutTests::testTheInstallsPlaceBySource() {
    const QByteArray choice = sourceText("interface/src/graphics/GraphicsBackendChoice.cpp");
    QVERIFY2(!choice.isEmpty(), "the source tree was not found above the test's folder");
    const QByteArray handler = bodyOf(choice, "void afterTheUntick(const gpu::ViewLoss& loss) {");
    QVERIFY(!handler.isEmpty());
    const int install = handler.indexOf("losscut::install(qApp)");
    const int menus = handler.indexOf("menu->cutForLoss()");
    const int gpuLost = handler.indexOf("notices->noteGpuLost(");
    const int pictureLost = handler.indexOf("notices->notePictureLost(");
    QVERIFY(install > 0 && menus > 0 && gpuLost > 0 && pictureLost > 0);
    // the install first, the menus beside it, both before either closing dialog is sent
    QVERIFY(install < menus);
    QVERIFY(menus - install < 200);
    QVERIFY(menus < gpuLost && menus < pictureLost);
    // one install and one menus cut in the whole file, and the old view-only filter is gone
    QCOMPARE(choice.count("losscut::install("), 1);
    QCOMPARE(choice.count("cutForLoss()"), 1);
    QCOMPARE(choice.count("ViewInputCut"), 0);
    QCOMPARE(choice.count("installEventFilter"), 0);
}

void LossInputCutTests::testTheHandOffsGuardBySource() {
    const QByteArray mainText = sourceText("interface/src/main.cpp");
    QVERIFY2(!mainText.isEmpty(), "the source tree was not found above the test's folder");
    // the hand-off is connected once, through the guard; the unguarded slot connection is gone
    QCOMPARE(mainText.count("&SingleInstance::urlHandedOff"), 1);
    QCOMPARE(mainText.count("&DomainSession::goToHandedOffUrl"), 0);
    QCOMPARE(mainText.count("goToHandedOffUrl("), 1);
    const int connection = mainText.indexOf("&SingleInstance::urlHandedOff");
    const int guard = mainText.indexOf("if (graphics::inputCutAfterLoss()) {", connection);
    const int leave = mainText.indexOf("return;", guard);
    const int follow = mainText.indexOf("goToHandedOffUrl(url)", connection);
    QVERIFY(connection > 0 && guard > connection && leave > guard && follow > leave);
    // the line a dropped address writes holds no address: no argument after its fixed text
    const int line = mainText.indexOf("An address handed over by another launch was not followed", guard);
    QVERIFY(line > guard && line < follow);
    const int lineEnd = mainText.indexOf('\n', line);
    QVERIFY(mainText.mid(line, lineEnd - line).endsWith("closing\");"));
}

namespace {

// how the app's source writes the application object where it installs something on it
const QList<QByteArray> APP_OBJECT_RECEIVERS { "qApp->", "qGuiApp->", "app->", "QCoreApplication::instance()->",
    "QGuiApplication::instance()->", "QApplication::instance()->" };

// every line under interface/src that installs an event filter on the application object, as "file: the line", sorted.
// Found by the receiver's spelling: the names above, and `this` (or no receiver) in the Application*.cpp files, where
// `this` is the application object. NOT found: an install through a pointer under another name; a new install on the
// application object is expected to be written like the three there are.
QStringList appObjectInstalls(int& filesRead) {
    QStringList found;
    filesRead = 0;
    QDir root(QCoreApplication::applicationDirPath());
    bool there = false;
    for (int up = 0; up < 10 && !there; ++up) {
        there = root.exists("interface/src/main.cpp") && root.exists("tests/loss-input-cut/src/LossInputCutTests.cpp");
        if (!there && !root.cdUp()) {
            break;
        }
    }
    if (!there) {
        return found;
    }
    const QDir sources(root.filePath("interface/src"));
    QDirIterator each(sources.path(), { "*.cpp", "*.h", "*.mm", "*.inl" }, QDir::Files, QDirIterator::Subdirectories);
    while (each.hasNext()) {
        const QString path = each.next();
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        ++filesRead;
        const QString name = sources.relativeFilePath(path);
        const bool theAppsOwnFile = name.startsWith("Application") && name.endsWith(".cpp");
        const QList<QByteArray> lines = file.readAll().split('\n');
        for (const QByteArray& whole : lines) {
            const QByteArray line = whole.trimmed();
            const int call = line.indexOf("installEventFilter(");
            if (call < 0 || line.startsWith("//")) {
                continue;
            }
            const QByteArray before = line.left(call);
            bool onTheApp = theAppsOwnFile && (before.isEmpty() || before.endsWith("this->"));
            for (const QByteArray& receiver : APP_OBJECT_RECEIVERS) {
                if (!before.endsWith(receiver)) {
                    continue;
                }
                // the whole name, not the end of a longer one (`mapp->`, `thing.app->`)
                const int at = before.size() - receiver.size();
                const char previous = at > 0 ? before.at(at - 1) : ' ';
                if (!QChar::fromLatin1(previous).isLetterOrNumber() && previous != '_' && previous != '>' && previous != '.') {
                    onTheApp = true;
                }
            }
            if (onTheApp) {
                found << name + ": " + QString::fromUtf8(line);
            }
        }
    }
    found.sort();
    return found;
}

}   // namespace

void LossInputCutTests::testTheAppObjectsFiltersBySource() {
    // Qt asks the filter installed LAST first, so a filter put on the application object after a loss would see every
    // event before the cut takes it. The installs on the application object are these three and no other: the
    // application's own (start-up), Build mode's (its first switch-on, refused after a loss) and the cut itself.
    int filesRead = 0;
    const QStringList found = appObjectInstalls(filesRead);
    QVERIFY2(filesRead > 100, "the app's sources were not found above the test's folder");
    const QStringList known {
        "ApplicationStartup.cpp: this->installEventFilter(this);",
        "editor/Editor.cpp: qApp->installEventFilter(this);",
        "graphics/LossInputCut.cpp: app->installEventFilter(new Filter(app));" };
    QCOMPARE(found, known);
    // Build mode's is made where Build mode is switched on, and that asks the cut first
    const QByteArray editor = sourceText("interface/src/editor/Editor.cpp");
    QVERIFY(editor.contains("inputCutAfterLoss()"));
    QCOMPARE(editor.count("installEventFilter("), 1);
}

namespace {

// every line of the files in folder (from the tree's root) that pattern matches, as "file: the line" (trimmed), sorted;
// comment lines left out. filesRead: how many files were read (0: the folder was not found above the test's folder).
QStringList linesMatching(const QString& folder, const QRegularExpression& pattern, int& filesRead) {
    QStringList found;
    filesRead = 0;
    QDir root(QCoreApplication::applicationDirPath());
    bool there = false;
    for (int up = 0; up < 10 && !there; ++up) {
        there = root.exists(folder) && root.exists("tests/loss-input-cut/src/LossInputCutTests.cpp");
        if (!there && !root.cdUp()) {
            break;
        }
    }
    if (!there) {
        return found;
    }
    const QDir sources(root.filePath(folder));
    QDirIterator each(sources.path(), { "*.cpp", "*.h", "*.mm", "*.inl" }, QDir::Files, QDirIterator::Subdirectories);
    while (each.hasNext()) {
        const QString path = each.next();
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        ++filesRead;
        const QString name = sources.relativeFilePath(path);
        for (const QByteArray& whole : file.readAll().split('\n')) {
            const QString line = QString::fromUtf8(whole.trimmed());
            if (!line.startsWith("//") && pattern.match(line).hasMatch()) {
                found << name + ": " + line;
            }
        }
    }
    found.sort();
    return found;
}

}   // namespace

void LossInputCutTests::testTheMicrophoneLatchBySource() {
    // After a lost picture the microphone stays muted until the app closes (AudioClient::muteForThisRun), however an
    // unmute is asked: the mute button, Cmd+M, the toggle-mute action, the visitor's own scripts or a controller's
    // push-to-talk. The client's mute has one writer, setMuted, and it refuses an unmute once the mark is set, so every
    // one of those ways is closed by the same lines. A world's script can't ask at all (ScriptApiPolicy).
    const QByteArray choice = sourceText("interface/src/graphics/GraphicsBackendChoice.cpp");
    const QByteArray client = sourceText("libraries/audio-client/src/AudioClient.cpp");
    const QByteArray audio = sourceText("interface/src/scripting/Audio.cpp");
    QVERIFY2(!choice.isEmpty() && !client.isEmpty() && !audio.isEmpty(),
             "the source tree was not found above the test's folder");

    // the loss's handler sets the mark once, with nothing that can fail first, before either closing dialog is sent
    const QByteArray handler = bodyOf(choice, "void afterTheUntick(const gpu::ViewLoss& loss) {");
    QVERIFY(!handler.isEmpty());
    const int latch = handler.indexOf("audioClient->muteForThisRun();");
    const int noted = handler.indexOf("notices->noteMicrophoneMutedForThisRun();");
    const int gpuLost = handler.indexOf("notices->noteGpuLost(");
    const int pictureLost = handler.indexOf("notices->notePictureLost(");
    QVERIFY(latch > 0 && noted > latch && gpuLost > noted && pictureLost > noted);
    QCOMPARE(choice.count("->muteForThisRun("), 1);
    QCOMPARE(choice.count("\"setMuted\""), 0);   // the old queued mute alone, which any unmute undid, is gone

    // the mark: set at once on the caller's thread, the mute itself asked after it; set in one place, never cleared
    const QByteArray mark = bodyOf(client, "void AudioClient::muteForThisRun() {");
    QVERIFY(!mark.isEmpty());
    const int set = mark.indexOf("if (_mutedForThisRun.exchange(true)) {");
    const int asked = mark.indexOf("setMuted(true, false);");
    QVERIFY(set > 0 && asked > set);
    int filesRead = 0;
    const QStringList markWrites = linesMatching("libraries/audio-client/src",
        QRegularExpression(R"(_mutedForThisRun\s*([|&^]?=[^=]|\.store\(|\.exchange\())"), filesRead);
    QVERIFY2(filesRead >= 5, "the audio client's sources were not found above the test's folder");
    QCOMPARE(markWrites, QStringList({ "AudioClient.cpp: if (_mutedForThisRun.exchange(true)) {" }));

    // the client's mute (_muted, private) has ONE writer, and it refuses an unmute before writing
    QCOMPARE(linesMatching("libraries/audio-client/src", QRegularExpression(R"(\b_muted\s*[|&^]?=[^=])"), filesRead),
             QStringList({ "AudioClient.cpp: _muted = muted;" }));
    const QStringList outsideTouches = linesMatching("interface/src", QRegularExpression(R"((->|\.)_muted\b)"), filesRead);
    QVERIFY2(filesRead >= 100, "the app's sources were not found above the test's folder");
    QCOMPARE(outsideTouches, QStringList());
    const QByteArray setter = bodyOf(client, "void AudioClient::setMuted(bool muted, bool emitSignal) {");
    QVERIFY(!setter.isEmpty());
    const int refusal = setter.indexOf("if (!muted && _mutedForThisRun) {");
    const int leave = setter.indexOf("return;", refusal);
    const int write = setter.indexOf("_muted = muted;");
    QVERIFY(refusal > 0 && leave > refusal && write > leave);

    // after the mark no microphone opens (a device change included), and a recording's sound stays home. The client
    // opens a microphone in one place, inside switchInputToAudioDevice, behind its release rule that names the mark
    QCOMPARE(linesMatching("libraries/audio-client/src", QRegularExpression(R"(_audioInput\s*=\s*new\b)"), filesRead),
             QStringList({ "AudioClient.cpp: _audioInput = new hifi::audio::Source(_inputDeviceInfo.getDevice(), _inputFormat, this);" }));
    const QByteArray opening = bodyOf(client, "bool AudioClient::switchInputToAudioDevice(");
    const int rule = opening.indexOf("(_noAudioInput || _mutedForThisRun ||");
    const int guarded = opening.indexOf("&& !releaseMicrophone) {", rule);
    const int opened = opening.indexOf("_audioInput = new ", guarded);
    QVERIFY(rule > 0 && guarded > rule && opened > guarded);
    QVERIFY(bodyOf(client, "void AudioClient::sendRecordedAudio(").contains("if (_audioPaused || _mutedForThisRun) {"));

    // push-to-talk's way: pressed = the Audio object's setMuted(false), which reaches the client only through setMuted
    QVERIFY(bodyOf(audio, "void Audio::handlePushedToTalk(bool enabled) {").contains("setMuted(false);"));
    for (const char* opening : { "void Audio::setMutedDesktop(bool isMuted) {", "void Audio::setMutedHMD(bool isMuted) {" }) {
        QVERIFY2(bodyOf(audio, opening).contains("QMetaObject::invokeMethod(client, \"setMuted\","), opening);
    }
}
