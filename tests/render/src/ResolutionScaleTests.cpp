//
//  ResolutionScaleTests.cpp
//  tests/render/src
//
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "ResolutionScaleTests.h"

#include <cmath>
#include <limits>

#include <QtCore/QVariant>
#include <QtCore/QVariantList>

#include <render/ResolutionScale.h>

using render::usableResolutionScale;

QTEST_MAIN(ResolutionScaleTests)

void ResolutionScaleTests::scalesInsideTheRangeAreKept() {
    QCOMPARE(usableResolutionScale(1.0f), 1.0f);
    QCOMPARE(usableResolutionScale(0.25f), 0.25f);   // the settings slider's lowest
    QCOMPARE(usableResolutionScale(0.5f), 0.5f);
    QCOMPARE(usableResolutionScale(1.5f), 1.5f);
}

void ResolutionScaleTests::theRangesEdgesAreKept() {
    QCOMPARE(usableResolutionScale(render::RESOLUTION_SCALE_MIN), render::RESOLUTION_SCALE_MIN);
    QCOMPARE(usableResolutionScale(render::RESOLUTION_SCALE_MAX), render::RESOLUTION_SCALE_MAX);
    QCOMPARE(render::RESOLUTION_SCALE_MIN, 0.1f);
    QCOMPARE(render::RESOLUTION_SCALE_MAX, 2.0f);
}

void ResolutionScaleTests::scalesOutsideTheRangeGiveTheFallback() {
    // not clamped to the nearest edge: the default
    QCOMPARE(usableResolutionScale(1000.0f), 1.0f);
    QCOMPARE(usableResolutionScale(5.0f), 1.0f);
    QCOMPARE(usableResolutionScale(std::nextafter(2.0f, 3.0f)), 1.0f);
    QCOMPARE(usableResolutionScale(std::nextafter(0.1f, 0.0f)), 1.0f);
    QCOMPARE(usableResolutionScale(0.0f), 1.0f);
    QCOMPARE(usableResolutionScale(-0.0f), 1.0f);
    QCOMPARE(usableResolutionScale(-1.0f), 1.0f);
    QCOMPARE(usableResolutionScale(std::numeric_limits<float>::max()), 1.0f);
    QCOMPARE(usableResolutionScale(std::numeric_limits<float>::denorm_min()), 1.0f);
}

void ResolutionScaleTests::valuesThatAreNoNumberGiveTheFallback() {
    QCOMPARE(usableResolutionScale(std::numeric_limits<float>::quiet_NaN()), 1.0f);
    QCOMPARE(usableResolutionScale(-std::numeric_limits<float>::quiet_NaN()), 1.0f);
    QCOMPARE(usableResolutionScale(std::numeric_limits<float>::infinity()), 1.0f);
    QCOMPARE(usableResolutionScale(-std::numeric_limits<float>::infinity()), 1.0f);
}

void ResolutionScaleTests::storedValuesThatAreNoNumberGiveTheFallback() {
    // a stored value reaches the function as the float its variant converts to (Setting::Handle<float>): text that is
    // no number and a list convert to 0, text that names a huge number, infinity or NaN converts to that
    QCOMPARE(usableResolutionScale(QVariant(QStringLiteral("not a number")).value<float>()), 1.0f);
    QCOMPARE(usableResolutionScale(QVariant(QString()).value<float>()), 1.0f);
    QCOMPARE(usableResolutionScale(QVariant(QVariantList { 2.0, 3.0 }).value<float>()), 1.0f);
    QCOMPARE(usableResolutionScale(QVariant(QStringLiteral("1e30")).value<float>()), 1.0f);
    QCOMPARE(usableResolutionScale(QVariant(QStringLiteral("inf")).value<float>()), 1.0f);
    QCOMPARE(usableResolutionScale(QVariant(QStringLiteral("nan")).value<float>()), 1.0f);
    QCOMPARE(usableResolutionScale(QVariant().value<float>()), 1.0f);
    // and text that does name a usable scale is one
    QCOMPARE(usableResolutionScale(QVariant(QStringLiteral("0.5")).value<float>()), 0.5f);
}

void ResolutionScaleTests::theFallbackIsTheCallers() {
    // a caller that keeps what it has passes its own value
    QCOMPARE(usableResolutionScale(1000.0f, 0.75f), 0.75f);
    QCOMPARE(usableResolutionScale(std::numeric_limits<float>::quiet_NaN(), 0.75f), 0.75f);
    QCOMPARE(usableResolutionScale(1.25f, 0.75f), 1.25f);
}

void ResolutionScaleTests::theSettersTestRefusesWhatIsNotUsable() {
    // the setter takes a value only when this is true (RenderScriptingInterface::forceViewportResolutionScale)
    QVERIFY(render::isUsableResolutionScale(1.0f));
    QVERIFY(render::isUsableResolutionScale(0.1f));
    QVERIFY(render::isUsableResolutionScale(2.0f));
    QVERIFY(!render::isUsableResolutionScale(0.0f));
    QVERIFY(!render::isUsableResolutionScale(-1.0f));
    QVERIFY(!render::isUsableResolutionScale(2.5f));
    QVERIFY(!render::isUsableResolutionScale(1000.0f));
    QVERIFY(!render::isUsableResolutionScale(std::numeric_limits<float>::quiet_NaN()));
    QVERIFY(!render::isUsableResolutionScale(std::numeric_limits<float>::infinity()));
    QVERIFY(!render::isUsableResolutionScale(-std::numeric_limits<float>::infinity()));
}
