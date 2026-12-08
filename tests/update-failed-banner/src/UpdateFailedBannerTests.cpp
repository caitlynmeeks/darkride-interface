//
//  UpdateFailedBannerTests.cpp
//  tests/update-failed-banner/src
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "UpdateFailedBannerTests.h"

#include <QtCore/QFile>
#include <QtTest/QtTest>

#include "ui/UpdateFailedBanner.h"

QTEST_GUILESS_MAIN(UpdateFailedBannerTests)

using updatefailedbanner::Kind;

namespace {
const QString AFTER = QStringLiteral(", so nothing changed. Darkride will try again by itself.");
const QString EXPIRED_AFTER = QStringLiteral(": the download expired, so nothing changed. Darkride will try again by itself.");
const QString REFUSED_AFTER = QStringLiteral(": it didn't pass its safety check, so nothing changed.");
}

void UpdateFailedBannerTests::testWordsWithVersion() {
    QCOMPARE(updatefailedbanner::words(Kind::InstallFailed, QStringLiteral("1.1.5.4")),
             QStringLiteral("Couldn't install Darkride 1.1.5.4, so nothing changed. ")
                 + QStringLiteral("Darkride will try again by itself."));
}

void UpdateFailedBannerTests::testWordsWithoutVersion() {
    QCOMPARE(updatefailedbanner::words(Kind::InstallFailed, QString()),
             QStringLiteral("Couldn't install the update, so nothing changed. Darkride will try again by itself."));
}

void UpdateFailedBannerTests::testExpiredWords() {
    QCOMPARE(updatefailedbanner::words(Kind::Expired, QStringLiteral("1.1.5.4")),
             QStringLiteral("Couldn't install Darkride 1.1.5.4: the download expired, so nothing changed. ")
                 + QStringLiteral("Darkride will try again by itself."));
    QCOMPARE(updatefailedbanner::words(Kind::Expired, QString()),
             QStringLiteral("Couldn't install the update: the download expired, so nothing changed. ")
                 + QStringLiteral("Darkride will try again by itself."));
}

void UpdateFailedBannerTests::testRefusedWords() {
    QCOMPARE(updatefailedbanner::words(Kind::Refused, QStringLiteral("1.1.5.4")),
             QStringLiteral("Couldn't install Darkride 1.1.5.4: it didn't pass its safety check, so nothing changed."));
    QCOMPARE(updatefailedbanner::words(Kind::Refused, QString()),
             QStringLiteral("Couldn't install the update: it didn't pass its safety check, so nothing changed."));
}

// The section builds each line as "Couldn't install " + named(false) + its ending, where named(false) is
// "Darkride <version>" or "the update": the rows above are those lines. Here the section's own source must still say
// exactly that, so a change to one of the two copies fails this row until the other follows.
void UpdateFailedBannerTests::testSettingsLineIsTheSame() {
    QFile file(QStringLiteral(SOFTWARE_UPDATE_SECTION_QML));
    QVERIFY2(file.open(QIODevice::ReadOnly | QIODevice::Text), qPrintable(file.fileName()));
    QStringList lines;
    for (const QString& line : QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'))) {
        lines << line.trimmed();
    }
    const QString start = QStringLiteral("return \"Couldn't install \" + named(false) + \"");
    const QString installFailed = start + AFTER + QStringLiteral("\";");
    const QString expired = start + EXPIRED_AFTER + QStringLiteral("\";");
    const QString refused = start + REFUSED_AFTER + QStringLiteral("\";");
    const QString named = QStringLiteral("return version !== \"\" ? \"Darkride \" + version")
        + QStringLiteral(" : (capital ? \"The update\" : \"the update\");");
    QCOMPARE(lines.count(installFailed), 1);
    QCOMPARE(lines.count(expired), 1);
    QCOMPARE(lines.count(refused), 1);
    QCOMPARE(lines.count(named), 1);
}
