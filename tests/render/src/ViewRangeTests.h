//
//  ViewRangeTests.h
//  tests/render/src
//
//  Copyright 2026 Darkride contributors.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_ViewRangeTests_h
#define hifi_ViewRangeTests_h

#include <QtTest/QtTest>

// The desktop view's field of view, near clip and far clip are held to the Settings panel's ranges
// (render/ViewRange.h): a finite number inside its range is kept, and anything else gives the fallback.
class ViewRangeTests : public QObject {
    Q_OBJECT

private slots:
    void theDefaultsAreUsable();
    void valuesInsideTheRangesAreKept();
    void theRangesEdgesAreKept();
    void valuesOutsideTheRangesGiveTheFallback();
    void valuesThatAreNoNumberGiveTheFallback();
    void storedValuesThatAreNoNumberGiveTheFallback();
    void theFallbackIsTheCallers();
    void anyUsablePairMakesAProjection();
    void theLoadAndTheSettersUseTheTests();
    void buildModesStoredFieldOfViewIsTested();
    void theStoredRenderMethodIsTested();
    void theAppliedRenderMethodIsForwardOnAForwardOnlyBackend();
    void theBannerNamesWhatWasPutBack();
    void theBannersWordsAreTheAgreedOnes();
    void theLoadRecordsWhatItPutBack();
};

#endif // hifi_ViewRangeTests_h
