//
//  SystemAlertTests.cpp
//  tests/system-alert/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "SystemAlertTests.h"

#include <QtTest/QtTest>

#include "ui/SystemAlertMac.h"

QTEST_GUILESS_MAIN(SystemAlertTests)

#if defined(Q_OS_MACOS)

using namespace systemalert::mac;

namespace {

// sentences of the length and punctuation the app passes (an apostrophe, brackets, a comma)
const QString TITLE = QStringLiteral("Vulkan couldn't start");
const QString BODY = QStringLiteral("Darkride needs to close. The Vulkan setting is now off, so when you open it again "
                                    "it uses its usual graphics (OpenGL).");
const QString BUTTON = QStringLiteral("Close Darkride");
const int WAIT = 120;

// the stand-in for the system's alert: counts its calls, keeps what it was given, answers as told
int calls = 0;
Text shown;
int shownWait = 0;
bool standInShows = true;
bool standInPressed = true;

bool standIn(const Text& text, int timeoutSeconds, bool& pressed) {
    ++calls;
    shown = text;
    shownWait = timeoutSeconds;
    pressed = standInPressed;
    return standInShows;
}

void reset() {
    calls = 0;
    shown = Text();
    shownWait = 0;
    standInShows = true;
    standInPressed = true;
}

}   // namespace

// the alert shows the caller's words unchanged, once, with the wait asked for
void SystemAlertTests::testTheWordsArriveAsGiven() {
    reset();
    QVERIFY(showClosingAlert(TITLE, BODY, BUTTON, WAIT, &standIn));
    QCOMPARE(calls, 1);
    QCOMPARE(shown.title, TITLE);
    QCOMPARE(shown.body, BODY);
    QCOMPARE(shown.button, BUTTON);
    QCOMPARE(shownWait, WAIT);
}

// true only for a press of the button: a wait that ran out and an alert the system could not show are both false
void SystemAlertTests::testOnlyAPressIsAnAnswer() {
    reset();
    QVERIFY(showClosingAlert(TITLE, BODY, BUTTON, WAIT, &standIn));   // the control: a press is true

    reset();
    standInPressed = false;                                           // shown, the wait ran out
    QVERIFY(!showClosingAlert(TITLE, BODY, BUTTON, WAIT, &standIn));
    QCOMPARE(calls, 1);

    reset();
    standInShows = false;                                             // the system could not show it
    standInPressed = true;                                            // whatever it left in the answer is not believed
    QVERIFY(!showClosingAlert(TITLE, BODY, BUTTON, WAIT, &standIn));
    QCOMPARE(calls, 1);
}

void SystemAlertTests::testRefusedTextsAreNeverShown_data() {
    QTest::addColumn<QString>("title");
    QTest::addColumn<QString>("body");
    QTest::addColumn<QString>("button");
    QTest::newRow("no title") << QString() << BODY << BUTTON;
    QTest::newRow("a title of spaces") << QStringLiteral("   ") << BODY << BUTTON;
    QTest::newRow("no body") << TITLE << QString() << BUTTON;
    QTest::newRow("no button") << TITLE << BODY << QString();
    QTest::newRow("a title too long") << QString(81, QLatin1Char('a')) << BODY << BUTTON;
    QTest::newRow("a body too long") << TITLE << QString(401, QLatin1Char('a')) << BUTTON;
    QTest::newRow("a button too long") << TITLE << BODY << QString(31, QLatin1Char('a'));
    QTest::newRow("a line break in the body") << TITLE << QStringLiteral("one\ntwo") << BUTTON;
    QTest::newRow("a control character in the title") << QStringLiteral("a\x1b[31m") << BODY << BUTTON;
    QTest::newRow("a tab in the button") << TITLE << BODY << QStringLiteral("Close\tDarkride");
}

// a text that is not the app's own kind of sentence is not shown at all (and nothing of it is cut to fit)
void SystemAlertTests::testRefusedTextsAreNeverShown() {
    QFETCH(QString, title);
    QFETCH(QString, body);
    QFETCH(QString, button);
    reset();
    QVERIFY(!showClosingAlert(title, body, button, WAIT, &standIn));
    QCOMPARE(calls, 0);
    Text text;
    QVERIFY(!prepare(title, body, button, WAIT, text));
    QVERIFY(text.title.isEmpty() && text.body.isEmpty() && text.button.isEmpty());

    // the control: the longest texts allowed are shown
    reset();
    QVERIFY(showClosingAlert(QString(80, QLatin1Char('a')), QString(400, QLatin1Char('a')),
                             QString(30, QLatin1Char('a')), WAIT, &standIn));
    QCOMPARE(calls, 1);
}

void SystemAlertTests::testRefusedWaitsAreNeverShown_data() {
    QTest::addColumn<int>("wait");
    QTest::addColumn<bool>("taken");
    QTest::newRow("for ever (0)") << 0 << false;
    QTest::newRow("negative") << -1 << false;
    QTest::newRow("under the shortest") << MIN_TIMEOUT_SECONDS - 1 << false;
    QTest::newRow("the shortest") << MIN_TIMEOUT_SECONDS << true;
    QTest::newRow("the longest") << MAX_TIMEOUT_SECONDS << true;
    QTest::newRow("over the longest") << MAX_TIMEOUT_SECONDS + 1 << false;
}

// an alert never waits for ever: a wait outside the limits is refused before anything is shown
void SystemAlertTests::testRefusedWaitsAreNeverShown() {
    QFETCH(int, wait);
    QFETCH(bool, taken);
    reset();
    QCOMPARE(showClosingAlert(TITLE, BODY, BUTTON, wait, &standIn), taken);
    QCOMPARE(calls, taken ? 1 : 0);
}

void SystemAlertTests::testNoDisplayIsNoAlert() {
    QVERIFY(!showClosingAlert(TITLE, BODY, BUTTON, WAIT, nullptr));
}

#else   // not macOS: there is no such alert; each row says so

void SystemAlertTests::testTheWordsArriveAsGiven() { QSKIP("macOS only"); }
void SystemAlertTests::testOnlyAPressIsAnAnswer() { QSKIP("macOS only"); }
void SystemAlertTests::testRefusedTextsAreNeverShown_data() {}
void SystemAlertTests::testRefusedTextsAreNeverShown() { QSKIP("macOS only"); }
void SystemAlertTests::testRefusedWaitsAreNeverShown_data() {}
void SystemAlertTests::testRefusedWaitsAreNeverShown() { QSKIP("macOS only"); }
void SystemAlertTests::testNoDisplayIsNoAlert() { QSKIP("macOS only"); }

#endif
