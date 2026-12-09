//
//  ViewRangeTests.cpp
//  tests/render/src
//
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "ViewRangeTests.h"

#include <cmath>
#include <limits>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QVariant>
#include <QtCore/QVariantList>

#include <ViewFrustum.h>
#include <render/Args.h>
#include <render/ViewRange.h>
#include <render/ViewResetNotice.h>

#include "graphics/ForwardOnlyView.h"   // interface/src: the applied render method's rule (a header alone)

using render::usableFieldOfView;
using render::usableNearClip;
using render::usableFarClip;

QTEST_MAIN(ViewRangeTests)

namespace {
    const float NOT_A_NUMBER = std::numeric_limits<float>::quiet_NaN();
    const float INFINITE = std::numeric_limits<float>::infinity();
    const float LARGEST = std::numeric_limits<float>::max();
    const float SMALLEST = std::numeric_limits<float>::denorm_min();

    // the source of one of the app's files, found by walking up from the test's folder
    QString appSource(const QString& relativePath) {
        QDir dir(QCoreApplication::applicationDirPath());
        for (int depth = 0; depth < 12; ++depth) {
            const QString path = dir.filePath(relativePath);
            if (QFile::exists(path)) {
                QFile file(path);
                if (file.open(QIODevice::ReadOnly)) {
                    return QString::fromUtf8(file.readAll());
                }
            }
            if (!dir.cdUp()) {
                break;
            }
        }
        return QString();
    }
}

void ViewRangeTests::theDefaultsAreUsable() {
    // the fallbacks the load passes must themselves pass, or a reset would be refused by the setter
    QVERIFY(render::isUsableFieldOfView(DEFAULT_FIELD_OF_VIEW_DEGREES));
    QVERIFY(render::isUsableNearClip(DEFAULT_NEAR_CLIP));
    QVERIFY(render::isUsableFarClip(DEFAULT_FAR_CLIP));
}

void ViewRangeTests::valuesInsideTheRangesAreKept() {
    QCOMPARE(usableFieldOfView(120.0f, 1.0f), 120.0f);
    QCOMPARE(usableFieldOfView(45.0f, 1.0f), 45.0f);
    QCOMPARE(usableFieldOfView(100.5f, 1.0f), 100.5f);
    QCOMPARE(usableNearClip(0.08f, 1.0f), 0.08f);
    QCOMPARE(usableNearClip(2.0f, 1.0f), 2.0f);
    QCOMPARE(usableFarClip(16384.0f, 1.0f), 16384.0f);
    QCOMPARE(usableFarClip(500.0f, 1.0f), 500.0f);
}

void ViewRangeTests::theRangesEdgesAreKept() {
    QCOMPARE(render::FIELD_OF_VIEW_MIN, 30.0f);
    QCOMPARE(render::FIELD_OF_VIEW_MAX, 150.0f);
    QCOMPARE(render::NEAR_CLIP_MIN, 0.01f);
    QCOMPARE(render::NEAR_CLIP_MAX, 5.0f);
    QCOMPARE(render::FAR_CLIP_MIN, 10.0f);
    QCOMPARE(render::FAR_CLIP_MAX, 100000.0f);
    QCOMPARE(usableFieldOfView(30.0f, 1.0f), 30.0f);
    QCOMPARE(usableFieldOfView(150.0f, 1.0f), 150.0f);
    QCOMPARE(usableNearClip(0.01f, 1.0f), 0.01f);
    QCOMPARE(usableNearClip(5.0f, 1.0f), 5.0f);
    QCOMPARE(usableFarClip(10.0f, 1.0f), 10.0f);
    QCOMPARE(usableFarClip(100000.0f, 1.0f), 100000.0f);
}

void ViewRangeTests::valuesOutsideTheRangesGiveTheFallback() {
    // not clamped to the nearest edge: the fallback
    const float fieldOfViews[] = { 0.0f, -0.0f, -120.0f, 1.0f, std::nextafter(30.0f, 0.0f), std::nextafter(150.0f, 200.0f),
        179.9f, 180.0f, 360.0f, 1.0e30f, LARGEST, SMALLEST };
    for (float value : fieldOfViews) {
        QCOMPARE(usableFieldOfView(value, 120.0f), 120.0f);
    }
    const float nearClips[] = { 0.0f, -0.0f, -0.08f, std::nextafter(0.01f, 0.0f), std::nextafter(5.0f, 6.0f), 100.0f, 1.0e30f,
        LARGEST, SMALLEST };
    for (float value : nearClips) {
        QCOMPARE(usableNearClip(value, 0.08f), 0.08f);
    }
    const float farClips[] = { 0.0f, -0.0f, -16384.0f, 1.0f, std::nextafter(10.0f, 0.0f), std::nextafter(100000.0f, 200000.0f),
        1.0e30f, LARGEST, SMALLEST };
    for (float value : farClips) {
        QCOMPARE(usableFarClip(value, 16384.0f), 16384.0f);
    }
}

void ViewRangeTests::valuesThatAreNoNumberGiveTheFallback() {
    const float values[] = { NOT_A_NUMBER, -NOT_A_NUMBER, INFINITE, -INFINITE };
    for (float value : values) {
        QCOMPARE(usableFieldOfView(value, 120.0f), 120.0f);
        QCOMPARE(usableNearClip(value, 0.08f), 0.08f);
        QCOMPARE(usableFarClip(value, 16384.0f), 16384.0f);
        QVERIFY(!render::isUsableFieldOfView(value));
        QVERIFY(!render::isUsableNearClip(value));
        QVERIFY(!render::isUsableFarClip(value));
    }
}

void ViewRangeTests::storedValuesThatAreNoNumberGiveTheFallback() {
    // a stored value reaches the tests as the float its variant converts to (Setting::Handle<float>): text that is
    // no number and a list convert to 0, text that names a huge number, infinity or NaN converts to that
    const QVariant stored[] = { QVariant(QStringLiteral("not a number")), QVariant(QString()),
        QVariant(QVariantList { 120.0, 3.0 }), QVariant(QStringLiteral("1e30")), QVariant(QStringLiteral("inf")),
        QVariant(QStringLiteral("nan")), QVariant() };
    for (const QVariant& value : stored) {
        QCOMPARE(usableFieldOfView(value.value<float>(), 120.0f), 120.0f);
        QCOMPARE(usableNearClip(value.value<float>(), 0.08f), 0.08f);
        QCOMPARE(usableFarClip(value.value<float>(), 16384.0f), 16384.0f);
    }
    // and text that does name a usable value is one
    QCOMPARE(usableFieldOfView(QVariant(QStringLiteral("90")).value<float>(), 120.0f), 90.0f);
    QCOMPARE(usableNearClip(QVariant(QStringLiteral("0.5")).value<float>(), 0.08f), 0.5f);
    QCOMPARE(usableFarClip(QVariant(QStringLiteral("2000")).value<float>(), 16384.0f), 2000.0f);
}

void ViewRangeTests::theFallbackIsTheCallers() {
    QCOMPARE(usableFieldOfView(1000.0f, 75.0f), 75.0f);
    QCOMPARE(usableNearClip(NOT_A_NUMBER, 0.2f), 0.2f);
    QCOMPARE(usableFarClip(INFINITE, 4000.0f), 4000.0f);
}

void ViewRangeTests::anyUsablePairMakesAProjection() {
    // the least far clip is above the greatest near clip
    QVERIFY(render::FAR_CLIP_MIN > render::NEAR_CLIP_MAX);
    QVERIFY(render::NEAR_CLIP_MIN > 0.0f);
    QVERIFY(render::FIELD_OF_VIEW_MIN > 0.0f);
    QVERIFY(render::FIELD_OF_VIEW_MAX < 180.0f);
}

void ViewRangeTests::theLoadAndTheSettersUseTheTests() {
    // by source: the load reads each stored value through its test, and each force function refuses what is not
    // usable before it stores or applies anything
    const QString source = appSource(QStringLiteral("interface/src/scripting/RenderScriptingInterface.cpp"));
    if (source.isEmpty()) {
        QSKIP("the app's source is not beside this build");
    }
    QCOMPARE(source.count(QStringLiteral("render::usableFieldOfView(storedFieldOfView, DEFAULT_FIELD_OF_VIEW_DEGREES)")), 1);
    QCOMPARE(source.count(QStringLiteral("render::usableFarClip(storedFarClip, DEFAULT_FAR_CLIP)")), 1);
    // the near clip is not taken from the settings file at all: the load starts from the default
    QCOMPARE(source.count(QStringLiteral("_nearClip = DEFAULT_NEAR_CLIP;")), 1);
    QCOMPARE(source.count(QStringLiteral("usableNearClip(")), 0);
    QCOMPARE(source.count(QStringLiteral("const float storedFieldOfView = _fieldOfViewSetting.get();")), 1);
    QCOMPARE(source.count(QStringLiteral("const float storedFarClip = _farClipSetting.get();")), 1);
    // no stored value of the three is read any other way
    QCOMPARE(source.count(QStringLiteral("_fieldOfViewSetting.get()")), 1);
    QCOMPARE(source.count(QStringLiteral("_farClipSetting.get()")), 1);
    QCOMPARE(source.count(QStringLiteral("_nearClipSetting.get()")), 1);
    // each force function's test comes before its store
    const struct { const char* test; const char* store; } order[] = {
        { "if (!render::isUsableFieldOfView(fieldOfView))", "_fieldOfViewSetting.set(fieldOfView)" },
        { "if (!render::isUsableFarClip(farClip))", "_farClipSetting.set(farClip)" },
        { "if (!render::isUsableNearClip(nearClip))", "_nearClipSetting.set(nearClip)" },
    };
    for (const auto& pair : order) {
        const int testAt = source.indexOf(QLatin1String(pair.test));
        const int storeAt = source.indexOf(QLatin1String(pair.store));
        QVERIFY2(testAt >= 0, pair.test);
        QVERIFY2(storeAt >= 0, pair.store);
        QVERIFY2(testAt < storeAt, pair.test);
        QCOMPARE(source.count(QLatin1String(pair.store)), 1);
    }
}

void ViewRangeTests::buildModesStoredFieldOfViewIsTested() {
    // by source: the field of view Build mode stored at its start is given back only through the test, and the
    // stored value is cleared whenever it is not 0
    const QString source = appSource(QStringLiteral("interface/src/editor/Editor.cpp"));
    if (source.isEmpty()) {
        QSKIP("the app's source is not beside this build");
    }
    const int readAt = source.indexOf(QStringLiteral("float stale = _fovBeforeBuild.get();"));
    const int notZeroAt = source.indexOf(QStringLiteral("if (stale != 0.0f) {"));
    const int testAt = source.indexOf(QStringLiteral("if (render::isUsableFieldOfView(stale)) {"));
    const int applyAt = source.indexOf(QStringLiteral("qApp->setFieldOfView(stale);"));
    QVERIFY(readAt >= 0);
    QVERIFY(notZeroAt > readAt);
    QVERIFY(testAt > notZeroAt);
    QVERIFY(applyAt > testAt);
    QCOMPARE(source.count(QStringLiteral("_fovBeforeBuild.get()")), 1);
    QCOMPARE(source.count(QStringLiteral("qApp->setFieldOfView(stale)")), 1);
}

void ViewRangeTests::theStoredRenderMethodIsTested() {
    // by source, the same load: a stored render method that is neither deferred nor forward is read as the default,
    // and the force function refuses what is no method before it stores it or sets a task's branch
    const QString source = appSource(QStringLiteral("interface/src/scripting/RenderScriptingInterface.cpp"));
    if (source.isEmpty()) {
        QSKIP("the app's source is not beside this build");
    }
    QCOMPARE(source.count(QStringLiteral("_renderMethod = usableRenderMethod(_renderMethodSetting.get());")), 1);
    QCOMPARE(source.count(QStringLiteral("_renderMethodSetting.get()")), 1);
    QVERIFY(source.contains(QStringLiteral("? method : (int)render::Args::RenderMethod::FORWARD;")));
    const int forceAt = source.indexOf(QStringLiteral("void RenderScriptingInterface::forceRenderMethod(RenderMethod renderMethod) {"));
    const int refuseAt = source.indexOf(QStringLiteral("if (!isValidRenderMethod(renderMethod)) {"));
    const int storeAt = source.indexOf(QStringLiteral("_renderMethodSetting.set((int)renderMethod);"));
    const int branchAt = source.indexOf(QStringLiteral("setBranch(appliedMethod)"));
    QVERIFY(forceAt >= 0);
    QVERIFY(refuseAt > forceAt);
    QVERIFY(storeAt > refuseAt);
    QVERIFY(branchAt > refuseAt);
}

void ViewRangeTests::theAppliedRenderMethodIsForwardOnAForwardOnlyBackend() {
    // the rule: the chosen method is applied, except where the run's graphics have only the forward renderer
    const int deferred = (int)render::Args::RenderMethod::DEFERRED;
    const int forward = (int)render::Args::RenderMethod::FORWARD;
    QCOMPARE(graphics::appliedRenderMethod(deferred, false, forward), deferred);
    QCOMPARE(graphics::appliedRenderMethod(forward, false, forward), forward);
    QCOMPARE(graphics::appliedRenderMethod(deferred, true, forward), forward);
    QCOMPARE(graphics::appliedRenderMethod(forward, true, forward), forward);

    // by source: the force function stores the CHOSEN method and gives every task's branch the APPLIED one (the
    // main view, the second view, the mirror slots: three places and no branch set from the chosen method); the
    // applied one comes from the rule and the backend's own answer; build mode re-applies the applied one too
    const QString source = appSource(QStringLiteral("interface/src/scripting/RenderScriptingInterface.cpp"));
    const QString editor = appSource(QStringLiteral("interface/src/editor/Editor.cpp"));
    if (source.isEmpty() || editor.isEmpty()) {
        QSKIP("the app's source is not beside this build");
    }
    QCOMPARE(source.count(QStringLiteral("_renderMethodSetting.set((int)renderMethod);")), 1);
    QCOMPARE(source.count(QStringLiteral("_renderMethodSetting.set(")), 1);
    QCOMPARE(source.count(QStringLiteral("setBranch(appliedMethod)")), 3);
    QCOMPARE(source.count(QStringLiteral("setBranch(")), 3);
    QCOMPARE(source.count(QStringLiteral("const bool forwardOnly = graphics::viewDrawsForwardOnly();")), 1);
    QCOMPARE(source.count(QStringLiteral(
        "const int appliedMethod = graphics::appliedRenderMethod((int)renderMethod, forwardOnly, (int)RenderMethod::FORWARD);")), 1);
    const int forceAt = source.indexOf(QStringLiteral("void RenderScriptingInterface::forceRenderMethod(RenderMethod renderMethod) {"));
    const int appliedAt = source.indexOf(QStringLiteral("const int appliedMethod = graphics::appliedRenderMethod("));
    const int firstBranchAt = source.indexOf(QStringLiteral("setBranch(appliedMethod)"));
    QVERIFY(forceAt >= 0);
    QVERIFY(appliedAt > forceAt);
    QVERIFY(firstBranchAt > appliedAt);
    QCOMPARE(editor.count(QStringLiteral("DeferredForwardSwitch")), 1);
    QCOMPARE(editor.count(QStringLiteral("setBranch(")), 1);
    QCOMPARE(editor.count(QStringLiteral(
        "config->setBranch((uint8_t)graphics::appliedRenderMethod(chosenMethod, graphics::viewDrawsForwardOnly(),")), 1);
    QCOMPARE(editor.count(QStringLiteral("getRenderMethod()")), 1);
}

void ViewRangeTests::theBannerNamesWhatWasPutBack() {
    using render::ViewResets;
    using render::viewResetBannerText;
    ViewResets resets;
    QVERIFY(!resets.any());
    QVERIFY(viewResetBannerText(resets) == nullptr);

    // all eight cases: the near clip never changes the banner, and alone it gives none
    for (int nearClip = 0; nearClip < 2; ++nearClip) {
        resets = ViewResets();
        resets.nearClip = (nearClip == 1);
        QVERIFY(viewResetBannerText(resets) == nullptr);
        QCOMPARE(resets.any(), nearClip == 1);

        resets.fieldOfView = true;
        QCOMPARE(viewResetBannerText(resets), render::VIEW_RESET_BANNER_FIELD_OF_VIEW);

        resets.farClip = true;
        QCOMPARE(viewResetBannerText(resets), render::VIEW_RESET_BANNER_BOTH);

        resets.fieldOfView = false;
        QCOMPARE(viewResetBannerText(resets), render::VIEW_RESET_BANNER_DRAW_DISTANCE);
    }
}

void ViewRangeTests::theBannersWordsAreTheAgreedOnes() {
    QCOMPARE(QString::fromUtf8(render::VIEW_RESET_BANNER_FIELD_OF_VIEW),
        QStringLiteral("Your field of view is back to standard, because the saved one was outside what Darkride can use. "
                       "You can change it in Settings > Displays."));
    QCOMPARE(QString::fromUtf8(render::VIEW_RESET_BANNER_DRAW_DISTANCE),
        QStringLiteral("Your draw distance is back to standard, because the saved one was outside what Darkride can use. "
                       "You can change it in Settings > Displays."));
    QCOMPARE(QString::fromUtf8(render::VIEW_RESET_BANNER_BOTH),
        QStringLiteral("Your field of view and draw distance are back to standard, because the saved ones were outside "
                       "what Darkride can use. You can change them in Settings > Displays."));
    QCOMPARE(QString::fromUtf8(render::VIEW_RESET_LOG_NEAR_CLIP),
        QStringLiteral("Near clip is back to standard: Darkride doesn't keep it between sessions."));
    // no number, code or file name reaches the visitor
    const char* texts[] = { render::VIEW_RESET_BANNER_FIELD_OF_VIEW, render::VIEW_RESET_BANNER_DRAW_DISTANCE,
        render::VIEW_RESET_BANNER_BOTH };
    for (const char* text : texts) {
        const QString words = QString::fromUtf8(text);
        for (const QChar c : words) {
            QVERIFY(!c.isDigit());
        }
        QVERIFY(words.endsWith(QStringLiteral("Settings > Displays.")));
    }
}

void ViewRangeTests::theLoadRecordsWhatItPutBack() {
    // by source: the load marks each of the three by the same test that chose its value, the near clip's line goes
    // to the log only, and the banner's text is handed out once
    const QString source = appSource(QStringLiteral("interface/src/scripting/RenderScriptingInterface.cpp"));
    if (source.isEmpty()) {
        QSKIP("the app's source is not beside this build");
    }
    QCOMPARE(source.count(QStringLiteral("_viewResetsAtLoad.fieldOfView = !render::isUsableFieldOfView(storedFieldOfView);")), 1);
    QCOMPARE(source.count(QStringLiteral("_viewResetsAtLoad.farClip = !render::isUsableFarClip(storedFarClip);")), 1);
    // the near clip's one read of the stored value is a comparison for the log, never the value used
    QCOMPARE(source.count(QStringLiteral("_viewResetsAtLoad.nearClip = (_nearClipSetting.get() != DEFAULT_NEAR_CLIP);")), 1);
    QCOMPARE(source.count(QStringLiteral("storedNearClip")), 0);
    QCOMPARE(source.count(QStringLiteral("qCWarning(interfaceapp) << render::VIEW_RESET_LOG_NEAR_CLIP;")), 1);
    const int takeAt = source.indexOf(QStringLiteral("QString RenderScriptingInterface::takeViewResetBannerText() {"));
    const int copyAt = source.indexOf(QStringLiteral("resets = _viewResetsAtLoad;"));
    const int clearAt = source.indexOf(QStringLiteral("_viewResetsAtLoad = render::ViewResets();"));
    const int textAt = source.indexOf(QStringLiteral("render::viewResetBannerText(resets)"));
    QVERIFY(takeAt >= 0);
    QVERIFY(copyAt > takeAt);
    QVERIFY(clearAt > copyAt);
    QVERIFY(textAt > clearAt);
    QCOMPARE(source.count(QStringLiteral("render::viewResetBannerText(")), 1);
}
