//
//  SystemAlertWinTests.cpp
//  tests/system-alert-win/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "SystemAlertWinTests.h"

#include <QtTest/QtTest>

#include "ui/SystemAlertWin.h"

QTEST_GUILESS_MAIN(SystemAlertWinTests)

#if defined(Q_OS_WIN)

using namespace systemalert::win;

namespace {

// the sentences the app passes (interface/src/ui/VulkanNoticeText.cpp, startCannotGoOnDialog)
const QString TITLE = QStringLiteral("Vulkan couldn't start");
const QString BODY = QStringLiteral("Darkride needs to close. The Vulkan setting is now off, so when you open it again "
                                    "it uses its usual graphics (OpenGL).");
const int WAIT = 120;

// the stand-in for the system's message box: counts its calls, keeps what it was given, answers as told
int calls = 0;
Text boxText;
int boxWait = 0;
bool standInShows = true;
bool standInAnswered = true;

bool standIn(const Text& text, int timeoutSeconds, bool& pressed) {
    ++calls;
    boxText = text;
    boxWait = timeoutSeconds;
    pressed = standInAnswered;
    return standInShows;
}

void reset() {
    calls = 0;
    boxText = Text();
    boxWait = 0;
    standInShows = true;
    standInAnswered = true;
}

}   // namespace

// the box shows the app's name as its caption and the caller's words unchanged: the title with a full stop, an empty
// line, the body; once, with the wait asked for
void SystemAlertWinTests::testTheWordsArriveAsGiven() {
    reset();
    QVERIFY(showClosingBoxThrough(TITLE, BODY, WAIT, &standIn));
    QCOMPARE(calls, 1);
    QCOMPARE(boxText.caption, QStringLiteral("Darkride"));
    QCOMPARE(boxText.text, TITLE + QStringLiteral(".\n\n") + BODY);
    QCOMPARE(boxText.text.count(QLatin1Char('\n')), 2);   // the two line breaks are ours, and the only ones
    QCOMPARE(boxWait, WAIT);
}

// true only when the person answered: a wait that ran out and a box the system could not show are both false
void SystemAlertWinTests::testOnlyAnAnswerIsAnAnswer() {
    reset();
    QVERIFY(showClosingBoxThrough(TITLE, BODY, WAIT, &standIn));    // the control: an answer is true

    reset();
    standInAnswered = false;                                 // shown, the wait ran out
    QVERIFY(!showClosingBoxThrough(TITLE, BODY, WAIT, &standIn));
    QCOMPARE(calls, 1);

    reset();
    standInShows = false;                                    // the system could not show it
    standInAnswered = true;                                  // whatever it left in the answer is not believed
    QVERIFY(!showClosingBoxThrough(TITLE, BODY, WAIT, &standIn));
    QCOMPARE(calls, 1);
}

void SystemAlertWinTests::testRefusedTextsAreNeverShown_data() {
    QTest::addColumn<QString>("title");
    QTest::addColumn<QString>("body");
    QTest::newRow("no title") << QString() << BODY;
    QTest::newRow("a title of spaces") << QStringLiteral("   ") << BODY;
    QTest::newRow("no body") << TITLE << QString();
    QTest::newRow("a title too long") << QString(81, QLatin1Char('a')) << BODY;
    QTest::newRow("a body too long") << TITLE << QString(401, QLatin1Char('a'));
    QTest::newRow("a line break in the body") << TITLE << QStringLiteral("one\ntwo");
    QTest::newRow("a control character in the title") << QStringLiteral("a\x1b[31m") << BODY;
    QTest::newRow("a tab in the body") << TITLE << QStringLiteral("Close\tDarkride");
}

// a text that is not the app's own kind of sentence is not shown at all (and nothing of it is cut to fit)
void SystemAlertWinTests::testRefusedTextsAreNeverShown() {
    QFETCH(QString, title);
    QFETCH(QString, body);
    reset();
    QVERIFY(!showClosingBoxThrough(title, body, WAIT, &standIn));
    QCOMPARE(calls, 0);
    Text text;
    QVERIFY(!prepare(title, body, WAIT, text));
    QVERIFY(text.caption.isEmpty() && text.text.isEmpty());

    // the control: the longest texts allowed are shown
    reset();
    QVERIFY(showClosingBoxThrough(QString(80, QLatin1Char('a')), QString(400, QLatin1Char('a')), WAIT, &standIn));
    QCOMPARE(calls, 1);
}

void SystemAlertWinTests::testRefusedWaitsAreNeverShown_data() {
    QTest::addColumn<int>("wait");
    QTest::addColumn<bool>("taken");
    QTest::newRow("for ever (0)") << 0 << false;
    QTest::newRow("negative") << -1 << false;
    QTest::newRow("under the shortest") << MIN_TIMEOUT_SECONDS - 1 << false;
    QTest::newRow("the shortest") << MIN_TIMEOUT_SECONDS << true;
    QTest::newRow("the longest") << MAX_TIMEOUT_SECONDS << true;
    QTest::newRow("over the longest") << MAX_TIMEOUT_SECONDS + 1 << false;
}

// a box never waits for ever: a wait outside the limits is refused before anything is shown
void SystemAlertWinTests::testRefusedWaitsAreNeverShown() {
    QFETCH(int, wait);
    QFETCH(bool, taken);
    reset();
    QCOMPARE(showClosingBoxThrough(TITLE, BODY, wait, &standIn), taken);
    QCOMPARE(calls, taken ? 1 : 0);
}

void SystemAlertWinTests::testNoDisplayIsNoBox() {
    QVERIFY(!showClosingBoxThrough(TITLE, BODY, WAIT, nullptr));
}

#else   // not Windows: there is no such box; each row says so

void SystemAlertWinTests::testTheWordsArriveAsGiven() { QSKIP("Windows only"); }
void SystemAlertWinTests::testOnlyAnAnswerIsAnAnswer() { QSKIP("Windows only"); }
void SystemAlertWinTests::testRefusedTextsAreNeverShown_data() {}
void SystemAlertWinTests::testRefusedTextsAreNeverShown() { QSKIP("Windows only"); }
void SystemAlertWinTests::testRefusedWaitsAreNeverShown_data() {}
void SystemAlertWinTests::testRefusedWaitsAreNeverShown() { QSKIP("Windows only"); }
void SystemAlertWinTests::testNoDisplayIsNoBox() { QSKIP("Windows only"); }

#endif
