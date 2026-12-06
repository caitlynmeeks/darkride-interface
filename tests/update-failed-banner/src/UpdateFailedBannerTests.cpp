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

namespace {
const QString AFTER = QStringLiteral(", so nothing changed. Darkride will try again by itself.");
}

void UpdateFailedBannerTests::testWordsWithVersion() {
    QCOMPARE(updatefailedbanner::words(QStringLiteral("1.1.5.4")),
             QStringLiteral("Couldn't install Darkride 1.1.5.4, so nothing changed. ")
                 + QStringLiteral("Darkride will try again by itself."));
}

void UpdateFailedBannerTests::testWordsWithoutVersion() {
    QCOMPARE(updatefailedbanner::words(QString()),
             QStringLiteral("Couldn't install the update, so nothing changed. Darkride will try again by itself."));
}

// The section builds its line as "Couldn't install " + named(false) + AFTER, where named(false) is "Darkride <version>"
// or "the update": the two rows above are those two lines. Here the section's own source must still say exactly that,
// so a change to one of the two copies fails this row until the other follows.
void UpdateFailedBannerTests::testSettingsLineIsTheSame() {
    QFile file(QStringLiteral(SOFTWARE_UPDATE_SECTION_QML));
    QVERIFY2(file.open(QIODevice::ReadOnly | QIODevice::Text), qPrintable(file.fileName()));
    QStringList lines;
    for (const QString& line : QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'))) {
        lines << line.trimmed();
    }
    const QString installFailed = QStringLiteral("return \"Couldn't install \" + named(false) + \"") + AFTER
        + QStringLiteral("\";");
    const QString named = QStringLiteral("return version !== \"\" ? \"Darkride \" + version")
        + QStringLiteral(" : (capital ? \"The update\" : \"the update\");");
    QCOMPARE(lines.count(installFailed), 1);
    QCOMPARE(lines.count(named), 1);
}
