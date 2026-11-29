//
//  CrashStartTests.cpp
//  tests/crash-start/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "CrashStartTests.h"

#include <vector>

#include <QtCore/QByteArray>
#include <QtCore/QList>

#include <ClientOptions.h>
#include <ui/CrashStartDecision.h>

QTEST_GUILESS_MAIN(CrashStartTests)

using namespace crashstart;

Q_DECLARE_METATYPE(crashstart::Inputs)
Q_DECLARE_METATYPE(crashstart::Form)

namespace {

const QString LAST_PLACE = "hifi://riskyworld/1,2,3";
const QString HOME = "hifi://homeworld/0,0,0";
const QString APP_SCHEME = "hifiapp";   // URL_SCHEME_HIFIAPP

// a start after an unexpected close, with a last place and a Home saved
Inputs crashed() {
    Inputs in;
    in.crashed = true;
    in.inARow = 1;
    in.lastPlace = LAST_PLACE;
    in.home = HOME;
    return in;
}

// parses the words as main() would hand them (the program's name first)
const ClientOptions& parsed(const QList<QByteArray>& words) {
    std::vector<const char*> argv { "darkride" };
    for (const QByteArray& word : words) {
        argv.push_back(word.constData());
    }
    ClientOptions::parse((int)argv.size(), argv.data());
    return ClientOptions::get();
}

// a start after an unexpected close, its flags taken from these words
Inputs crashedWith(const QList<QByteArray>& words) {
    Inputs in = crashed();
    takeOptions(in, parsed(words), APP_SCHEME);
    return in;
}

}   // namespace

void CrashStartTests::init() {
    qunsetenv("HIFI_ALLOW_MULTIPLE_INSTANCES");
}

void CrashStartTests::testDecision_data() {
    QTest::addColumn<Inputs>("in");
    QTest::addColumn<Form>("form");
    QTest::addColumn<bool>("explore");
    QTest::addColumn<QString>("goTo");
    QTest::addColumn<QString>("kept");

    Inputs in = crashed();
    in.crashed = false;
    QTest::newRow("no marker: no change (the negative control)") << in << Form::None << false << "" << "";
    in = crashed();
    in.skip = true;
    QTest::newRow("--testScript or --allowMultipleInstances: no change") << in << Form::None << false << "" << "";
    in = crashed();
    in.firstRun = true;
    QTest::newRow("first run: no change") << in << Form::None << false << "" << "";
    in = crashed();
    in.typedUrl = true;
    QTest::newRow("typed --url: no change") << in << Form::None << false << "" << "";

    in = crashed();
    QTest::newRow("last place -> Home, Open Last Place") << in << Form::LastPlaceToHome << false << HOME << LAST_PLACE;
    in = crashed();
    in.home = "";
    QTest::newRow("no Home saved -> Explore, Open Last Place") << in << Form::LastPlaceToExplore << true << "" << LAST_PLACE;
    in = crashed();
    in.home = "hifi://RiskyWorld/9,9,9";
    QTest::newRow("closed AT Home (another spot, another case) -> Explore, Open Home")
        << in << Form::HomeToExplore << true << "" << "hifi://RiskyWorld/9,9,9";

    in = crashed();
    in.link = true;
    in.linkAddress = "darkride://elsewhere";
    QTest::newRow("link -> Home, Open Link") << in << Form::LinkToHome << false << HOME << "darkride://elsewhere";
    in.linkAddress = "darkride://homeworld/5,5,5";
    QTest::newRow("link into Home's world -> Explore, Open Link")
        << in << Form::LinkToExplore << true << "" << "darkride://homeworld/5,5,5";
    in.linkAddress = "darkride://x";
    in.home = "";
    QTest::newRow("link, no Home -> Explore, Open Link") << in << Form::LinkToExplore << true << "" << "darkride://x";
    in = crashed();
    in.home = LAST_PLACE;
    in.link = true;
    in.linkAddress = "darkride://elsewhere";
    QTest::newRow("link, closed AT Home -> Explore, Open Link")
        << in << Form::LinkToExplore << true << "" << "darkride://elsewhere";

    // security's rows: from the second unexpected close in a row, no world at all (a place where Darkride closes within
    // seconds is never saved as the last place, so Home or the last place may be where it closes, start after start)
    in = crashed();
    in.inARow = 2;
    QTest::newRow("second in a row, Home elsewhere -> Explore, Open Home") << in << Form::HomeToExplore << true << "" << HOME;
    in.home = "";
    QTest::newRow("second in a row, no Home -> Explore, Open Last Place")
        << in << Form::LastPlaceToExplore << true << "" << LAST_PLACE;
    in = crashed();
    in.inARow = 2;
    in.link = true;
    in.linkAddress = "darkride://elsewhere";
    QTest::newRow("second in a row, link, a safe Home -> Explore, Open Link")
        << in << Form::LinkToExplore << true << "" << "darkride://elsewhere";
    in = crashed();
    in.inARow = 1;
    QTest::newRow("first in a row: Home as before") << in << Form::LastPlaceToHome << false << HOME << LAST_PLACE;

    in = crashed();
    in.lastPlace = "file:///tmp/a.json";
    in.home = "file:///tmp/a.json";
    QTest::newRow("file:// world, same file -> Explore") << in << Form::HomeToExplore << true << "" << "file:///tmp/a.json";
    in = crashed();
    in.lastPlace = "hifi://1.2.3.4:40102/x";
    in.home = "hifi://1.2.3.4:40104/x";
    QTest::newRow("same host, another port = another world -> Home")
        << in << Form::LastPlaceToHome << false << "hifi://1.2.3.4:40104/x" << "hifi://1.2.3.4:40102/x";
}

void CrashStartTests::testDecision() {
    QFETCH(Inputs, in);
    QFETCH(Form, form);
    QFETCH(bool, explore);
    QFETCH(QString, goTo);
    QFETCH(QString, kept);
    const Decision decision = decide(in);
    QCOMPARE((int)decision.form, (int)form);
    QCOMPARE(decision.explore, explore);
    QCOMPARE(decision.goTo, goTo);
    QCOMPARE(decision.kept, kept);
}

void CrashStartTests::testSameWorld() {
    QVERIFY(sameWorld("hifi://World/1,2,3", "darkride://world/9,9,9"));
    QVERIFY(!sameWorld("hifi://world:40102/", "hifi://world:40104/"));
    QVERIFY(sameWorld("file:///tmp/a.json", "file:///tmp/a.json"));
    QVERIFY(!sameWorld("file:///tmp/a.json", "file:///tmp/b.json"));
    QVERIFY(!sameWorld("file:///tmp/a.json", "hifi://tmp/a.json"));
    QVERIFY(!sameWorld("", HOME));
    QVERIFY(!sameWorld("/1,2,3", "/1,2,3"));    // a path alone names no world
}

// security's rows: after "--" the quoted link is ONE word, so options written inside it are not options
void CrashStartTests::testALinkCannotSwitchItOff() {
    const Inputs in = crashedWith({ "--", "darkride://x --allowMultipleInstances --testScript y" });
    QVERIFY(!in.skip);
    QVERIFY(in.link);
    QCOMPARE((int)decide(in).form, (int)Form::LinkToHome);
}

void CrashStartTests::testALinkIsNotATypedUrl() {
    const Inputs in = crashedWith({ "--", "darkride://x --url y" });
    QVERIFY(!in.typedUrl);
    QVERIFY(in.link);
    const Decision decision = decide(in);
    QCOMPARE((int)decision.form, (int)Form::LinkToHome);
    QCOMPARE(decision.goTo, HOME);
}

// typed on the command line (a launcher's or a kit's; a web page can't type one): the start is as asked
void CrashStartTests::testTypedOptions() {
    Inputs in = crashedWith({ "--url", "hifi://y" });
    QVERIFY(in.typedUrl);
    QVERIFY(!in.link);
    QCOMPARE((int)decide(in).form, (int)Form::None);

    in = crashedWith({ "--url", "hifi://y", "--", "darkride://x" });   // --url wins over a link
    QVERIFY(in.typedUrl);
    QVERIFY(!in.link);
    QCOMPARE((int)decide(in).form, (int)Form::None);

    in = crashedWith({ "--testScript", "t.js" });
    QVERIFY(in.skip);
    QCOMPARE((int)decide(in).form, (int)Form::None);

    in = crashedWith({ "--allowMultipleInstances" });
    QVERIFY(in.skip);
    QCOMPARE((int)decide(in).form, (int)Form::None);

    in = crashedWith({});   // nothing typed: the remembered start, made safe
    QVERIFY(!in.skip && !in.typedUrl && !in.link);
    QCOMPARE((int)decide(in).form, (int)Form::LastPlaceToHome);
}
